#include "document/document_kind_registry.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <deque>
#include <map>
#include <mutex>
#include <ranges>
#include <set>
#include <shared_mutex>
#include <utility>

namespace cppwiki::document {

namespace {

struct RegistryEntry {
  // Owned by Impl::descriptors for the registry's whole lifetime.
  const DocumentKindDescriptor* descriptor = nullptr;
  // Borrowed from Impl::interned_keys, which never shrinks: the DocumentKind values handed out
  // for this kind keep naming it after the kind is unregistered.
  std::string_view interned_key;
  // Position in registration order, which the key-sorted map does not keep.
  std::uint64_t order{};
};

}  // namespace

class DocumentKindRegistry::Impl {
 public:
  // Keys of every kind ever registered here. Never shrinks; see RegistryEntry::interned_key.
  std::deque<std::string> interned_keys;
  // Every descriptor ever registered here, including ones since unregistered or replaced by
  // AttachEditorFactory(). Kept so that pointers handed out stay valid, as the header promises.
  std::deque<std::shared_ptr<const DocumentKindDescriptor>> descriptors;
  std::map<std::string, RegistryEntry, std::less<>> entries;
  std::uint64_t next_order = 0;

  // Guards the four members above.
  std::shared_mutex mutex;

  // Guards logged_keys and logged_missing_default.
  std::mutex log_mutex;

  // A missing or unregistered kind is expected for every record that predates kinds, so the
  // fallback is reported once per key rather than once per document.
  std::set<std::string, std::less<>> logged_keys;
  bool logged_missing_default = false;

  void LogUnknownKeyOnce(std::string_view key);
  void LogMissingDefaultOnce(const DocumentKind& kind);
};

void DocumentKindRegistry::Impl::LogUnknownKeyOnce(std::string_view key) {
  std::lock_guard lock(log_mutex);
  if (!logged_keys.insert(std::string(key)).second) {
    return;
  }
  spdlog::warn("Unknown document kind '{}'; treating documents of that kind as '{}'", key,
               kWikiPageKey);
}

void DocumentKindRegistry::Impl::LogMissingDefaultOnce(const DocumentKind& kind) {
  std::lock_guard lock(log_mutex);
  if (logged_missing_default) {
    return;
  }
  logged_missing_default = true;
  spdlog::error(
      "The default document kind '{}' is not registered; treating documents of kind "
      "'{}' as BlockNote content",
      kWikiPageKey, kind.key());
}

DocumentKindRegistry::DocumentKindRegistry() : impl_(std::make_unique<Impl>()) {}

DocumentKindRegistry::~DocumentKindRegistry() = default;

auto DocumentKindRegistry::Default() -> DocumentKindRegistry& {
  // Leaked on purpose: see the header.
  static const auto registry = [] {
    auto* value = new DocumentKindRegistry();
    RegisterBuiltInDocumentKinds(*value);
    return value;
  }();
  return *registry;
}

auto DocumentKindRegistry::Register(DocumentKindDescriptor descriptor)
    -> std::optional<DocumentKindRegistrationError> {
  if (descriptor.key.empty()) {
    return DocumentKindRegistrationError::kEmptyKey;
  }
  if (!descriptor.validator) {
    return DocumentKindRegistrationError::kMissingValidator;
  }
  if (!descriptor.make_empty_snapshot) {
    return DocumentKindRegistrationError::kMissingEmptySnapshot;
  }

  auto owned = std::make_shared<const DocumentKindDescriptor>(std::move(descriptor));
  std::unique_lock lock(impl_->mutex);
  if (impl_->entries.contains(owned->key)) {
    return DocumentKindRegistrationError::kDuplicateKey;
  }

  impl_->interned_keys.emplace_back(owned->key);
  auto entry = RegistryEntry{
      .descriptor = owned.get(),
      .interned_key = impl_->interned_keys.back(),
      .order = impl_->next_order++,
  };
  impl_->descriptors.push_back(std::move(owned));
  impl_->entries.emplace(std::string(entry.interned_key), entry);
  return std::nullopt;
}

auto DocumentKindRegistry::AttachEditorFactory(const DocumentKind& kind,
                                               DocumentKindEditorFactory factory) -> bool {
  std::unique_lock lock(impl_->mutex);
  const auto found = impl_->entries.find(kind.key());
  if (found == impl_->entries.end() || found->second.descriptor->editor_factory) {
    return false;
  }

  // The old descriptor stays owned by impl_->descriptors for readers still holding it.
  auto updated = DocumentKindDescriptor(*found->second.descriptor);
  updated.editor_factory = std::move(factory);
  auto owned = std::make_shared<const DocumentKindDescriptor>(std::move(updated));
  found->second.descriptor = owned.get();
  impl_->descriptors.push_back(std::move(owned));
  return true;
}

auto DocumentKindRegistry::Unregister(std::string_view key) -> bool {
  std::unique_lock lock(impl_->mutex);
  const auto found = impl_->entries.find(key);
  if (found == impl_->entries.end()) {
    return false;
  }
  impl_->entries.erase(found);
  return true;
}

auto DocumentKindRegistry::Find(std::string_view key) const -> const DocumentKindDescriptor* {
  std::shared_lock lock(impl_->mutex);
  const auto found = impl_->entries.find(key);
  return found == impl_->entries.end() ? nullptr : found->second.descriptor;
}

auto DocumentKindRegistry::Find(const DocumentKind& kind) const -> const DocumentKindDescriptor* {
  return Find(kind.key());
}

auto DocumentKindRegistry::DescriptorFor(const DocumentKind& kind) const
    -> const DocumentKindDescriptor* {
  if (const auto* descriptor = Find(kind); descriptor != nullptr) {
    return descriptor;
  }

  // Not registered: same answer as for an unknown persisted key, so a document never goes
  // unhandled because the kind that owns it is gone.
  impl_->LogUnknownKeyOnce(kind.key());
  const auto* fallback = Find(DocumentKind::kWikiPage);
  if (fallback == nullptr) {
    impl_->LogMissingDefaultOnce(kind);
  }
  return fallback;
}

auto DocumentKindRegistry::FromKey(std::string_view key) const -> DocumentKind {
  {
    std::shared_lock lock(impl_->mutex);
    const auto found = impl_->entries.find(key);
    if (found != impl_->entries.end()) {
      return DocumentKind{found->second.interned_key};
    }
  }
  impl_->LogUnknownKeyOnce(key);
  return DocumentKind::kWikiPage;
}

auto DocumentKindRegistry::All() const -> std::vector<const DocumentKindDescriptor*> {
  std::shared_lock lock(impl_->mutex);
  auto entries = std::vector<const RegistryEntry*>{};
  entries.reserve(impl_->entries.size());
  for (const auto& entry : impl_->entries | std::views::values) {
    entries.push_back(&entry);
  }

  std::sort(entries.begin(), entries.end(), [](const RegistryEntry* lhs, const RegistryEntry* rhs) {
    return lhs->order < rhs->order;
  });

  auto result = std::vector<const DocumentKindDescriptor*>{};
  result.reserve(entries.size());
  for (const auto* entry : entries) {
    result.push_back(entry->descriptor);
  }
  return result;
}

auto DocumentKindRegistry::Importable() const -> std::vector<const DocumentKindDescriptor*> {
  auto result = All();
  std::erase_if(result, [](const DocumentKindDescriptor* descriptor) {
    const auto& exchange = descriptor->file_exchange;
    return exchange.import_extensions.empty() && !exchange.sniff_content;
  });

  // All() already ordered by registration, which settles equal sniff_order values.
  std::stable_sort(result.begin(), result.end(),
                   [](const DocumentKindDescriptor* lhs, const DocumentKindDescriptor* rhs) {
                     const auto& lhs_exchange = lhs->file_exchange;
                     const auto& rhs_exchange = rhs->file_exchange;
                     if (lhs_exchange.sniff_content && rhs_exchange.sniff_content) {
                       return lhs_exchange.sniff_order < rhs_exchange.sniff_order;
                     }
                     return static_cast<bool>(lhs_exchange.sniff_content) &&
                            !rhs_exchange.sniff_content;
                   });
  return result;
}

auto ToString(DocumentKindRegistrationError error) -> std::string_view {
  switch (error) {
    case DocumentKindRegistrationError::kEmptyKey:
      return "empty_key";
    case DocumentKindRegistrationError::kDuplicateKey:
      return "duplicate_key";
    case DocumentKindRegistrationError::kMissingValidator:
      return "missing_validator";
    case DocumentKindRegistrationError::kMissingEmptySnapshot:
      return "missing_empty_snapshot";
  }
  return "unknown_registration_error";
}

auto DocumentKindFromKey(const std::string& key) -> DocumentKind {
  return DocumentKindRegistry::Default().FromKey(key);
}

}  // namespace cppwiki::document
