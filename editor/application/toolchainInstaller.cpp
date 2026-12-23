#include "editor/application/toolchainInstaller.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMessageBox>
#include <QPushButton>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

namespace {
struct ToolchainPaths {
    QString bundledCli;
    QString bundledRuntime;
    QString installedCli;
    QString installedRuntime;
    QString config;
};

QByteArray digest(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file))
        return {};
    return hash.result();
}

bool filesMatch(const QString& left, const QString& right) {
    const QFileInfo leftInfo(left);
    const QFileInfo rightInfo(right);
    return leftInfo.isFile() && rightInfo.isFile() &&
           leftInfo.size() == rightInfo.size() && digest(left) == digest(right);
}

ToolchainPaths paths() {
#ifdef Q_OS_MACOS
    const QDir contents(QCoreApplication::applicationDirPath() + "/..");
#else
    const QDir contents(QCoreApplication::applicationDirPath());
#endif
    const QString installRoot =
        QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
        "/Atlas Engine/toolchains/" + ATLAS_TOOLCHAIN_VERSION;
    const QString home = QDir::homePath();
#ifdef Q_OS_WIN
    const QString cliName = "atlas.exe";
    const QString runtimeName = "runtime.dll";
#elif defined(Q_OS_MACOS)
    const QString cliName = "atlas";
    const QString runtimeName = "runtime.dylib";
#else
    const QString cliName = "atlas";
    const QString runtimeName = "runtime.so";
#endif
#ifdef Q_OS_MACOS
    const QString bundledCli = contents.filePath("Helpers/" + cliName);
    const QString bundledRuntime =
        contents.filePath("Frameworks/" + runtimeName);
#else
    const QString bundledCli = contents.filePath(cliName);
    const QString bundledRuntime = contents.filePath(runtimeName);
#endif
    return {bundledCli, bundledRuntime, installRoot + "/bin/" + cliName,
            installRoot + "/lib/" + runtimeName,
            home + "/.atlas/config.json"};
}

QJsonObject readConfig(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    return document.isObject() ? document.object() : QJsonObject();
}

bool configMatches(const ToolchainPaths& toolchain) {
    const QJsonObject root = readConfig(toolchain.config);
    const QJsonObject entry = root.value(ATLAS_TOOLCHAIN_VERSION).toObject();
    const QJsonObject onboarding = entry.value("onboardingData").toObject();
    return onboarding.value("atlasExecutablePath").toString() ==
               toolchain.installedCli &&
           onboarding.value("runtimeLib").toString() ==
               toolchain.installedRuntime;
}

bool copyFile(const QString& source, const QString& destination,
              QString* error) {
    QFile input(source);
    if (!input.open(QIODevice::ReadOnly)) {
        *error = input.errorString();
        return false;
    }
    QSaveFile output(destination);
    if (!output.open(QIODevice::WriteOnly)) {
        *error = output.errorString();
        return false;
    }
    while (!input.atEnd()) {
        const QByteArray data = input.read(1024 * 1024);
        if (data.isEmpty() && input.error() != QFileDevice::NoError) {
            *error = input.errorString();
            return false;
        }
        if (output.write(data) != data.size()) {
            *error = output.errorString();
            return false;
        }
    }
    if (!output.commit()) {
        *error = output.errorString();
        return false;
    }
    if (!QFile::setPermissions(destination, QFile::permissions(source))) {
        *error = QStringLiteral("Could not apply permissions to %1")
                     .arg(destination);
        return false;
    }
    return true;
}

bool writeConfig(const ToolchainPaths& toolchain, QString* error) {
    QJsonObject root = readConfig(toolchain.config);
    QJsonObject entry = root.value(ATLAS_TOOLCHAIN_VERSION).toObject();
    QJsonObject onboarding = entry.value("onboardingData").toObject();
    onboarding.insert("atlasExecutablePath", toolchain.installedCli);
    onboarding.insert("runtimeLib", toolchain.installedRuntime);
    entry.insert("onboardingData", onboarding);
    root.insert(ATLAS_TOOLCHAIN_VERSION, entry);

    const QFileInfo configInfo(toolchain.config);
    if (!QDir().mkpath(configInfo.absolutePath())) {
        *error = QStringLiteral("Could not create %1")
                     .arg(configInfo.absolutePath());
        return false;
    }
    QSaveFile output(toolchain.config);
    if (!output.open(QIODevice::WriteOnly)) {
        *error = output.errorString();
        return false;
    }
    const QByteArray data = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (output.write(data) != data.size() || !output.commit()) {
        *error = output.errorString();
        return false;
    }
    return true;
}

QString siblingEsbuild(const QString& cli) {
    return QFileInfo(cli).dir().filePath("esbuild.exe");
}

bool isInstalled(const ToolchainPaths& toolchain) {
    const QString esbuild = siblingEsbuild(toolchain.bundledCli);
    return filesMatch(toolchain.bundledCli, toolchain.installedCli) &&
           filesMatch(toolchain.bundledRuntime, toolchain.installedRuntime) &&
           (!QFileInfo(esbuild).isFile() ||
            filesMatch(esbuild, siblingEsbuild(toolchain.installedCli))) &&
           configMatches(toolchain);
}

bool promptDismissed() {
    QSettings settings("Neutral Software", "Atlas Engine");
    return settings.value("toolchain/installationPromptDismissed", false)
        .toBool();
}

void setPromptDismissed(bool dismissed) {
    QSettings settings("Neutral Software", "Atlas Engine");
    settings.setValue("toolchain/installationPromptDismissed", dismissed);
    settings.sync();
}

bool installToolchain(const ToolchainPaths& toolchain, QWidget* parent,
                      bool reportExistingInstallation, bool silent = false) {
    if (isInstalled(toolchain)) {
        setPromptDismissed(false);
        if (reportExistingInstallation) {
            QMessageBox::information(
                parent, "Atlas Toolchain Ready",
                "The bundled Atlas toolchain is already installed for this user.");
        }
        return true;
    }

    const QFileInfo cliInfo(toolchain.installedCli);
    const QFileInfo runtimeInfo(toolchain.installedRuntime);
    const QString esbuild = siblingEsbuild(toolchain.bundledCli);
    QString error;
    if (!QDir().mkpath(cliInfo.absolutePath()) ||
        !QDir().mkpath(runtimeInfo.absolutePath())) {
        error = "Could not create the Atlas toolchain directory.";
    } else if (!copyFile(toolchain.bundledCli, toolchain.installedCli,
                         &error) ||
               !copyFile(toolchain.bundledRuntime,
                         toolchain.installedRuntime, &error) ||
               (QFileInfo(esbuild).isFile() &&
                !copyFile(esbuild, siblingEsbuild(toolchain.installedCli),
                          &error)) ||
               !writeConfig(toolchain, &error)) {
    }
    if (!error.isEmpty()) {
        QMessageBox::critical(parent, "Toolchain Installation Failed", error);
        return false;
    }

    setPromptDismissed(false);
    if (!silent) {
        QMessageBox::information(
            parent, "Atlas Toolchain Installed",
            "The Atlas toolchain is ready. Projects can now be created, run, and exported from Atlas Engine.");
    }
    return true;
}
}

bool ToolchainInstaller::ensureInstalled(QWidget* parent) {
    const ToolchainPaths toolchain = paths();
    if (!QFileInfo::exists(toolchain.bundledCli) ||
        !QFileInfo::exists(toolchain.bundledRuntime))
        return true;

    if (configMatches(toolchain) &&
        QFileInfo(toolchain.installedCli).isFile() &&
        QFileInfo(toolchain.installedRuntime).isFile()) {
        return installToolchain(toolchain, parent, false, true);
    }
    if (promptDismissed())
        return false;

    QMessageBox prompt(parent);
    prompt.setWindowTitle("Welcome to Atlas Engine");
    prompt.setIcon(QMessageBox::Information);
    prompt.setText("Install the Atlas toolchain for this user?");
    prompt.setInformativeText(
        "Atlas Engine includes the command-line tools and runtime required to create, run, and export projects. They will be installed for your user and do not require administrator access.");
    auto* installButton = prompt.addButton("Install Toolchain",
                                           QMessageBox::AcceptRole);
    prompt.addButton("Not Now", QMessageBox::RejectRole);
    prompt.setDefaultButton(installButton);
    prompt.exec();
    if (prompt.clickedButton() != installButton) {
        setPromptDismissed(true);
        return false;
    }

    return installToolchain(toolchain, parent, false);
}

bool ToolchainInstaller::install(QWidget* parent) {
    const ToolchainPaths toolchain = paths();
    if (!QFileInfo::exists(toolchain.bundledCli) ||
        !QFileInfo::exists(toolchain.bundledRuntime)) {
        QMessageBox::warning(
            parent, "Atlas Toolchain Unavailable",
            "This copy of Atlas Engine does not include the packaged toolchain.");
        return false;
    }
    return installToolchain(toolchain, parent, true);
}

QString ToolchainInstaller::executablePath() {
    const ToolchainPaths toolchain = paths();
    const QDir applicationDirectory(QCoreApplication::applicationDirPath());
    const QString cliName = QFileInfo(toolchain.bundledCli).fileName();
    const QStringList candidates{
        toolchain.bundledCli,
        toolchain.installedCli,
        applicationDirectory.filePath("../../target/debug/" + cliName),
        applicationDirectory.filePath("../../target/release/" + cliName),
#ifdef Q_OS_WIN
        applicationDirectory.filePath("atlas.exe")};
#else
        applicationDirectory.filePath("atlas")};
#endif
    for (const QString& candidate : candidates) {
        const QFileInfo info(candidate);
        if (info.isFile() && info.isExecutable())
            return info.absoluteFilePath();
    }
    return QStandardPaths::findExecutable("atlas");
}

bool ToolchainInstaller::run(const QStringList& arguments,
                             const QString& workingDirectory,
                             QString* errorMessage) {
    const QString executable = executablePath();
    if (executable.isEmpty()) {
        if (errorMessage != nullptr)
            *errorMessage = "Atlas CLI was not found. Install the Atlas toolchain from the Tools menu.";
        return false;
    }

    QProcess process;
    process.setWorkingDirectory(workingDirectory);
    process.start(executable, arguments);
    process.closeWriteChannel();
    if (!process.waitForStarted()) {
        if (errorMessage != nullptr)
            *errorMessage = process.errorString();
        return false;
    }
    process.waitForFinished(-1);
    if (process.exitStatus() == QProcess::NormalExit &&
        process.exitCode() == 0) {
        return true;
    }

    if (errorMessage != nullptr) {
        QString output = QString::fromUtf8(process.readAllStandardError()).trimmed();
        if (output.isEmpty())
            output = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
        *errorMessage = output.isEmpty() ? process.errorString() : output;
    }
    return false;
}

QProcess* ToolchainInstaller::start(
    const QStringList& arguments, const QString& workingDirectory,
    QObject* parent, std::function<void(bool, const QString&)> finished,
    QString* errorMessage) {
    const QString executable = executablePath();
    if (executable.isEmpty()) {
        if (errorMessage != nullptr)
            *errorMessage = "Atlas CLI was not found. Install the Atlas toolchain from the Tools menu.";
        return nullptr;
    }
    auto* process = new QProcess(parent);
    process->setWorkingDirectory(workingDirectory);
    QObject::connect(
        process, &QProcess::finished, parent,
        [process, finished](int exitCode, QProcess::ExitStatus status) {
            const bool succeeded =
                status == QProcess::NormalExit && exitCode == 0;
            QString output =
                QString::fromUtf8(process->readAllStandardError()).trimmed();
            if (output.isEmpty())
                output = QString::fromUtf8(process->readAllStandardOutput())
                             .trimmed();
            process->deleteLater();
            finished(succeeded, succeeded ? QString() : output);
        });
    QObject::connect(process, &QProcess::errorOccurred, parent,
                     [process, finished](QProcess::ProcessError error) {
                         if (error != QProcess::FailedToStart)
                             return;
                         const QString message = process->errorString();
                         process->deleteLater();
                         finished(false, message);
                     },
                     Qt::QueuedConnection);
    process->start(executable, arguments);
    process->closeWriteChannel();
    return process;
}
