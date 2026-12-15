#include <QDir>
#include <QFileInfo>
#include <QString>
#include <QWebEngineUrlScheme>

#include "app/application.h"
#include "core/logging.h"

namespace {

void RegisterAttachmentUrlScheme() {
  QWebEngineUrlScheme scheme(QByteArrayLiteral("cppwiki-attachment"));
  scheme.setSyntax(QWebEngineUrlScheme::Syntax::Host);
  scheme.setFlags(QWebEngineUrlScheme::SecureScheme | QWebEngineUrlScheme::LocalScheme |
                  QWebEngineUrlScheme::LocalAccessAllowed);
  QWebEngineUrlScheme::registerScheme(scheme);
}

// QtWebEngine searches for its Hunspell .bdic dictionaries in a Qt-install-specific
// directory unless QTWEBENGINE_DICTIONARIES_PATH is set. Packaged builds ship the
// dictionaries next to the executable (bin/qtwebengine_dictionaries on Linux/Windows,
// Contents/MacOS/qtwebengine_dictionaries on macOS), so point the engine there before the
// first QWebEngineProfile is created. Must run before Application (and therefore MainWindow/
// QWebEngineView) exists.
void ConfigureSpellCheckDictionariesPath(const char* argv0) {
  if (qEnvironmentVariableIsSet("QTWEBENGINE_DICTIONARIES_PATH")) {
    return;
  }

  QString executable_directory;
#if defined(Q_OS_LINUX)
  const QFileInfo proc_exe(QStringLiteral("/proc/self/exe"));
  if (proc_exe.exists()) {
    const auto canonical = proc_exe.canonicalFilePath();
    if (!canonical.isEmpty()) {
      executable_directory = QFileInfo(canonical).absolutePath();
    }
  }
#endif
  if (executable_directory.isEmpty()) {
    executable_directory = QFileInfo(QString::fromLocal8Bit(argv0)).absolutePath();
  }

  const auto dictionaries =
      QDir(executable_directory).filePath(QStringLiteral("qtwebengine_dictionaries"));
  if (QFileInfo::exists(dictionaries)) {
    qputenv("QTWEBENGINE_DICTIONARIES_PATH", dictionaries.toUtf8());
  }
}

}  // namespace

int main(int argc, char* argv[]) {
  RegisterAttachmentUrlScheme();
  ConfigureSpellCheckDictionariesPath(argv[0]);
  cppwiki::logging::ConfigureBaseLogging();
  cppwiki::Application application(argc, argv);
  return application.Run();
}
