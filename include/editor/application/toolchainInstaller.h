#ifndef ATLAS_TOOLCHAININSTALLER_H
#define ATLAS_TOOLCHAININSTALLER_H

#include <QString>
#include <QStringList>

#include <functional>

class QObject;
class QProcess;
class QWidget;

namespace ToolchainInstaller {
bool ensureInstalled(QWidget* parent = nullptr);
bool install(QWidget* parent = nullptr);
QString executablePath();
bool run(const QStringList& arguments, const QString& workingDirectory,
         QString* errorMessage = nullptr);
QProcess* start(const QStringList& arguments, const QString& workingDirectory,
                QObject* parent,
                std::function<void(bool, const QString&)> finished,
                QString* errorMessage = nullptr);
}

#endif
