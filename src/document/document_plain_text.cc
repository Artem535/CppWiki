#include "document/document_plain_text.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <rfl/Generic.hpp>
#include <rfl/json.hpp>
#include <string>

#include "document/block_note_snapshot.h"

namespace cppwiki::document {
namespace {

auto ExtractInlineText(const rfl::Generic& content) -> std::string {
  if (const auto text = rfl::to_string(content)) {
    return *text;
  }
  const auto items = rfl::to_array(content);
  if (!items) {
    return {};
  }
  std::string text;
  for (const auto& item : *items) {
    const auto object = rfl::to_object(item);
    if (!object) {
      continue;
    }
    const auto text_value = object->get("text");
    if (!text_value) {
      continue;
    }
    if (const auto piece = rfl::to_string(*text_value)) {
      text += *piece;
    }
  }
  return text;
}

auto AppendBlockText(const BlockNoteBlockSnapshot& block, std::string& out) -> void {
  if (block.content) {
    const auto text = ExtractInlineText(*block.content);
    if (!text.empty()) {
      if (!out.empty()) {
        out += '\n';
      }
      out += text;
    }
  }
  if (block.children) {
    for (const auto& child : *block.children) {
      AppendBlockText(child, out);
    }
  }
}

auto CollectJsonStrings(const QJsonValue& value, std::string& out) -> void {
  if (value.isString()) {
    const auto text = value.toString().toStdString();
    if (!text.empty()) {
      if (!out.empty()) {
        out += '\n';
      }
      out += text;
    }
    return;
  }
  if (value.isArray()) {
    for (const auto& item : value.toArray()) {
      CollectJsonStrings(item, out);
    }
    return;
  }
  if (value.isObject()) {
    const auto object = value.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
      CollectJsonStrings(it.value(), out);
    }
  }
}

}  // namespace

auto BlockNotePlainText(const BlockNoteDocumentSnapshot& snapshot) -> std::string {
  std::string text;
  if (snapshot.blocks) {
    for (const auto& block : *snapshot.blocks) {
      AppendBlockText(block, text);
    }
  }
  return text;
}

auto BlockNotePlainTextFromSnapshot(const QByteArray& snapshot_json) -> std::string {
  if (snapshot_json.isEmpty()) {
    return {};
  }
  auto parsed = rfl::json::read<BlockNoteDocumentSnapshot>(
      std::string(snapshot_json.constData(), static_cast<std::size_t>(snapshot_json.size())));
  if (!parsed) {
    return {};
  }
  return BlockNotePlainText(parsed.value());
}

auto JsonPlainTextFromSnapshot(const QByteArray& snapshot_json) -> std::string {
  const auto document = QJsonDocument::fromJson(snapshot_json);
  if (document.isNull()) {
    return {};
  }
  std::string out;
  if (document.isArray()) {
    CollectJsonStrings(document.array(), out);
  } else if (document.isObject()) {
    CollectJsonStrings(document.object(), out);
  }
  return out;
}

}  // namespace cppwiki::document
