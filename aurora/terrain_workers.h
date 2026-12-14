#pragma once

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <exception>
#include <functional>
#include <future>
#include <memory>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace aurora {

class TerrainWorkers {
  public:
    static TerrainWorkers &get() {
        static TerrainWorkers pool;
        return pool;
    }

    template <typename Function>
    auto submit(Function work, bool urgent = false) {
        using Result = std::invoke_result_t<Function &>;
        auto task = std::make_shared<std::packaged_task<Result()>>(std::move(work));
        auto result = task->get_future();
        {
            std::lock_guard lock(mutex);
            if (urgent)
                queue.emplace_front([task] { (*task)(); });
            else
                queue.emplace_back([task] { (*task)(); });
        }
        ready.notify_one();
        return result;
    }

    template <typename Function>
    void forRanges(size_t count, size_t grain, Function run) {
        if (count <= grain) {
            run(0, count);
            return;
        }
        const auto lanes = std::min(workers.size() + 1, (count - 1) / grain + 1);
        std::vector<std::future<void>> tasks;
        tasks.reserve(lanes - 1);
        std::exception_ptr failure;
        const auto itemsPerLane = count / lanes;
        const auto remainder = count % lanes;
        const auto start = [&](size_t lane) {
            return lane * itemsPerLane + std::min(lane, remainder);
        };
        try {
            for (size_t lane = 1; lane < lanes; ++lane) {
                tasks.push_back(submit([&, begin = start(lane), end = start(lane + 1)] {
                    run(begin, end);
                }, true));
            }
            run(0, start(1));
        } catch (...) {
            failure = std::current_exception();
        }
        for (auto &task : tasks) {
            try {
                task.get();
            } catch (...) {
                if (!failure)
                    failure = std::current_exception();
            }
        }
        if (failure)
            std::rethrow_exception(failure);
    }

  private:
    TerrainWorkers() {
        const auto cores = std::max(std::thread::hardware_concurrency(), 2u);
        const auto workerCount = std::clamp(cores / 2, 1u, 12u);
        workers.reserve(workerCount);
        for (unsigned int i = 0; i < workerCount; ++i) {
            workers.emplace_back([this](std::stop_token stop) {
                for (;;) {
                    std::function<void()> work;
                    {
                        std::unique_lock lock(mutex);
                        ready.wait(lock, stop, [this] { return !queue.empty(); });
                        if (stop.stop_requested())
                            return;
                        work = std::move(queue.front());
                        queue.pop_front();
                    }
                    work();
                }
            });
        }
    }

    std::mutex mutex;
    std::condition_variable_any ready;
    std::deque<std::function<void()>> queue;
    std::vector<std::jthread> workers;
};

}
