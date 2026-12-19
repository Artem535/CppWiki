#ifndef CPPWIKI_SRC_PLUGINS_API_CONNECTOR_H_
#define CPPWIKI_SRC_PLUGINS_API_CONNECTOR_H_

#include <cstddef>
#include <string>

namespace cppwiki::plugins {

// Connector lifecycle surface. A connector owns its periodic sync loop; the host asks it to
// sync explicitly (tests/settings) and reads a small thread-safe status snapshot. Failure details
// are user-readable and must never contain credentials or document bodies.
enum class ConnectorState { kIdle, kSyncing, kError };

struct ConnectorStatus {
  ConnectorState state = ConnectorState::kIdle;
  std::string message;
  std::string cursor;
  std::string last_synced_at;
  std::size_t imported = 0;
  std::size_t updated = 0;
  std::size_t untouched = 0;
  std::size_t removed = 0;
  std::size_t conflicts = 0;
};

class IConnector {
 public:
  virtual ~IConnector() = default;

  // Schedules a sync on the connector's own worker and returns immediately. Returns false when
  // the connector is not started or stopping. A requested full reconciliation asks the connector
  // to re-scan the remote catalogue and notice removed documents, not to discard local state.
  virtual auto SyncNow(bool full_reconcile = false) -> bool = 0;
  [[nodiscard]] virtual auto Status() const -> ConnectorStatus = 0;
};

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_API_CONNECTOR_H_
