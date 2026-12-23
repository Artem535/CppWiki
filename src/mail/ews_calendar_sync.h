#ifndef CPPWIKI_SRC_MAIL_EWS_CALENDAR_SYNC_H_
#define CPPWIKI_SRC_MAIL_EWS_CALENDAR_SYNC_H_

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>

#include "mail/ews_transport.h"
#include "plugins/api/services.h"

namespace cppwiki::mail {

struct EwsCalendarSyncConfig {
  EwsConfig ews;
  std::string workspace_id = "default";
  std::filesystem::path state_path;
};

struct EwsCalendarSyncResult {
  std::size_t imported = 0;
  std::size_t updated = 0;
  std::size_t removed = 0;
  std::size_t skipped = 0;
  std::size_t conflicts = 0;
};

// One-way Exchange -> CppWiki sync of the default calendar folder. SyncFolderItems changes are
// collected until IncludesLastItemInRange, then the changed items are fetched and mapped to
// calendarEvent documents. The cursor and per-item local mapping are persisted only after the
// complete sync succeeds. Remote deletions soft-delete through DocumentAccess::Trash; a remote
// update to a locally modified imported event is skipped and counted as a conflict.
[[nodiscard]] auto SyncEwsCalendar(const EwsCalendarSyncConfig& config,
                                   plugins::IDocumentAccess& documents, std::string* error)
    -> std::optional<EwsCalendarSyncResult>;

}  // namespace cppwiki::mail

#endif  // CPPWIKI_SRC_MAIL_EWS_CALENDAR_SYNC_H_
