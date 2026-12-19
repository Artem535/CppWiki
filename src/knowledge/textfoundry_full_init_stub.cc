// TextFoundryEngine v0.2.1 defines Engine::FullInit() only in engine_objectbox_init.cc,
// which is built only when TEXTFOUNDRY_ENGINE_BUILD_OBJECTBOX_STORE is enabled. CppWiki
// deliberately disables that store (it persists Context Packs through its own repositories),
// but engine.cc.o still references FullInit(). Linkers may pull engine.cc.o in when resolving
// weak symbols from the archive, so a clean Release build needs a definition of FullInit().
//
// CppWiki never constructs tf::Engine itself; this stub only keeps the link valid. If a future
// consumer does construct Engine without ObjectBox, fail loudly instead of silently running
// without a repository.

#include <stdexcept>

#include "tf/engine.h"

namespace tf {

void Engine::FullInit() {
  throw std::logic_error(
      "TextFoundryEngine's ObjectBox store is disabled in CppWiki; inject block/composition "
      "repositories explicitly instead of using Engine::FullInit()");
}

}  // namespace tf
