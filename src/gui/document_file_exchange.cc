#include "gui/document_file_exchange.h"

#include <QJsonDocument>
#include <QStringList>

#include "document/document_kind_registry.h"

namespace cppwiki::gui::document_file_exchange {

auto FileDialogNameFilterForKind(document::DocumentKind kind) -> QString {
  const auto* descriptor = document::DocumentKindRegistry::Default().DescriptorFor(kind);
  if (descriptor == nullptr || descriptor->file_exchange.export_extension.empty()) {
    return QString();
  }
  return QString::fromStdString(descriptor->file_exchange.dialog_name_filter);
}

auto FileExtensionForKind(document::DocumentKind kind) -> QString {
  const auto* descriptor = document::DocumentKindRegistry::Default().DescriptorFor(kind);
  if (descriptor == nullptr) {
    return QString();
  }
  return QString::fromStdString(descriptor->file_exchange.export_extension);
}

auto ImportAnyKindNameFilter() -> QString {
  auto extensions = QStringList{};
  auto filters = QStringList{};
  for (const auto* descriptor : document::DocumentKindRegistry::Default().Importable()) {
    const auto& exchange = descriptor->file_exchange;
    if (!exchange.dialog_name_filter.empty()) {
      filters.append(QString::fromStdString(exchange.dialog_name_filter));
    }
    for (const auto& extension : exchange.import_extensions) {
      // Two kinds share ".json", and a file dialog should offer it once.
      const auto pattern = QStringLiteral("*.") + QString::fromStdString(extension);
      if (!extensions.contains(pattern)) {
        extensions.append(pattern);
      }
    }
  }

  auto sections = QStringList{};
  if (!extensions.isEmpty()) {
    sections.append(
        QStringLiteral("All supported files (%1)").arg(extensions.join(QLatin1Char(' '))));
  }
  sections.append(filters);
  return sections.join(QStringLiteral(";;"));
}

auto DetectImportableDocumentKind(const QString& file_name, const QString& content)
    -> std::optional<document::DocumentKind> {
  const auto& registry = document::DocumentKindRegistry::Default();
  const auto importable = registry.Importable();
  const auto parsed = QJsonDocument::fromJson(content.toUtf8());

  if (parsed.isObject()) {
    for (const auto* descriptor : importable) {
      if (descriptor->file_exchange.sniff_content &&
          descriptor->file_exchange.sniff_content(parsed)) {
        return registry.FromKey(descriptor->key);
      }
    }
  }

  const auto lower_name = file_name.toLower();
  for (const auto* descriptor : importable) {
    if (descriptor->file_exchange.sniff_content) {
      continue;
    }
    for (const auto& extension : descriptor->file_exchange.import_extensions) {
      if (lower_name.endsWith(QStringLiteral(".") + QString::fromStdString(extension))) {
        return registry.FromKey(descriptor->key);
      }
    }
  }

  return std::nullopt;
}

}  // namespace cppwiki::gui::document_file_exchange
