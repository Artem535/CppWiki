#include "document/block_note_snapshot.h"

#include <QJsonDocument>
#include <QJsonObject>

#include "core/qt_string.h"
#include "document/document.h"

namespace cppwiki::document {

auto MakeBlockNoteSnapshotJson(std::string_view document_id, std::string_view title,
                               const QJsonArray& blocks) -> QByteArray {
  QJsonObject document;
  document.insert(QStringLiteral("id"), ToQString(document_id));
  document.insert(QStringLiteral("schema_version"), static_cast<int>(SchemaVersion::kV1));
  document.insert(QStringLiteral("title"), ToQString(title));
  document.insert(QStringLiteral("blocks"), blocks);
  return QJsonDocument(document).toJson(QJsonDocument::Compact);
}

}  // namespace cppwiki::document
