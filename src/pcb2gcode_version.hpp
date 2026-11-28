#ifndef PCB2GCODE_VERSION_HPP
#define PCB2GCODE_VERSION_HPP

#if __has_include("config.h")
#include "config.h"
#else
#define PCB2GCODE_PROJECT_VERSION "unknown"
#define PACKAGE "pcb2gcode"
#define PACKAGE_BUGREPORT "unknown"
#define PACKAGE_NAME "pcb2gcode"
#define PACKAGE_STRING "pcb2gcode unknown"
#define PACKAGE_TARNAME "pcb2gcode"
#define PACKAGE_URL "unknown"
#define PACKAGE_VERSION "unknown"
#define VERSION "unknown"
#endif

// Returns the git commit string (e.g. from `git describe`) or nullptr if
// built without git version metadata.
const char* pcb2gcode_git_version();

#endif // PCB2GCODE_VERSION_HPP
