#pragma once
#include <QLibraryInfo>
#include <QProcess>
#include <QStringList>
#include <stdexcept>
#include <cstdio>

namespace jqt_moc
{
  // Runs during macro expansion, not in the application's event loop.
  inline jank::runtime::object_ref generate(char const *source, char const *options)
  {
    auto executable{ qEnvironmentVariable("JQT_MOC") };
    if(executable.isEmpty())
      executable = QLibraryInfo::path(QLibraryInfo::LibraryExecutablesPath) + "/moc";
    QProcess process;
    auto args{ QStringList{ "-i" } + QProcess::splitCommand(QString::fromUtf8(options)) };
    process.start(executable, args);
    if(!process.waitForStarted(10000))
      throw std::runtime_error("jank-qt moc: " + process.errorString().toStdString());
    process.write(source);
    process.closeWriteChannel();
    if(!process.waitForFinished(30000))
    {
      process.kill();
      process.waitForFinished();
      throw std::runtime_error("jank-qt moc: process timed out or failed: " + process.errorString().toStdString());
    }
    auto diagnostics{ process.readAllStandardError() };
    if(process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
      throw std::runtime_error("jank-qt moc: " + diagnostics.toStdString());
    if(!diagnostics.isEmpty()) fprintf(stderr, "%s", diagnostics.constData());
    auto generated{ process.readAllStandardOutput() };
    if(generated.isEmpty()) throw std::runtime_error("jank-qt moc: no meta-object code generated");
    auto combined{ QByteArray(source) + '\n' + generated };
    return jank::runtime::make_box(combined.constData());
  }
}
