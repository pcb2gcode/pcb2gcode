#include "pcb2gcode_version.hpp"

const char* pcb2gcode_git_version() {
#ifdef GIT_VERSION
  return GIT_VERSION;
#else
  return nullptr;
#endif
}
