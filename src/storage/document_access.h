#ifndef CPPWIKI_SRC_STORAGE_DOCUMENT_ACCESS_H_
#define CPPWIKI_SRC_STORAGE_DOCUMENT_ACCESS_H_

#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "plugins/api/services.h"

namespace cppwiki::storage {

class LocalDocumentRepository;

// Platform implementation of IDocumentAccess backed by the local document repository. It is a
// host-service adapter: plugins see only the scoped DocumentAccess facade, never the repository.
// Search providers can enumerate live documents with their metadata and the host-extracted
// plain text (title + '\n' + kind plain-text body). Writes validate the target kind's snapshot
// through DocumentValidator and update an existing document; creating a new document needs
// metadata the current Write signature does not carry and is not supported yet.
class RepositoryDocumentAccess final : public plugins::IDocumentAccess {
 public:
  explicit RepositoryDocumentAccess(std::shared_ptr<LocalDocumentRepository> repository = nullptr);
  RepositoryDocumentAccess(const RepositoryDocumentAccess&) = delete;
  auto operator=(const RepositoryDocumentAccess&) -> RepositoryDocumentAccess& = delete;
  ~RepositoryDocumentAccess() override = default;

  void SetRepository(std::shared_ptr<LocalDocumentRepository> repository);

  auto Read(std::string_view kind, std::string_view id) -> std::optional<std::string> override;
  auto Write(std::string_view kind, std::string_view id, std::string_view body) -> bool override;
  auto List(std::string_view kind) -> std::vector<std::string> override;
  [[nodiscard]] auto ListDocuments() -> std::vector<plugins::DocumentAccessEntry> override;
  [[nodiscard]] auto Save(const plugins::DocumentWrite& write) -> bool override;
  [[nodiscard]] auto Trash(std::string_view kind, std::string_view id) -> bool override;

 private:
  [[nodiscard]] auto CurrentRepository() const -> std::shared_ptr<LocalDocumentRepository>;

  mutable std::mutex mutex_;
  std::shared_ptr<LocalDocumentRepository> repository_;
};

}  // namespace cppwiki::storage

#endif  // CPPWIKI_SRC_STORAGE_DOCUMENT_ACCESS_H_
