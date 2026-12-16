#ifndef PORT_PATHS_H
#define PORT_PATHS_H

#include "common.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Host user-data locations.  The platform default is
 *   Windows: %LOCALAPPDATA%\Glover (or %APPDATA%\Glover)
 *   Linux:   $XDG_DATA_HOME/glover (or $HOME/.local/share/glover)
 *   other:   ./Glover
 * A non-empty $GLOVER_DATA_DIR overrides the platform default, and
 * portPathsSetUserDataDir() overrides both (used by the --data-dir CLI flag). */
int  portPathsSetUserDataDir(const char *dir);
int  portPathsUserDataDir(char *out, size_t cap);
int  portPathsEnsureDir(const char *path);
int  portPathsEnsureSubdir(const char *subdir, char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* PORT_PATHS_H */
