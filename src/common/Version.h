/* Version.h -- the rews release and commit for a tool's VERSIONINFO (O-M10).
 *
 * Included from a tool's .rc. FILEVERSION and the FileVersion string stay the
 * original's version, which the tool's .rc spells out itself. This header only
 * supplies the rews release for PRODUCTVERSION and the ProductVersion string,
 * and a Comments string that names the release and the commit, so two builds
 * from different commits can be told apart.
 *
 *   PRODUCTVERSION REWS_PRODUCTVERSION
 *   VALUE "ProductVersion", REWS_PRODUCTVERSION_STR
 *   VALUE "Comments", REWS_COMMENTS_STR
 *
 * The build passes the numbers to rc.exe as preprocessor definitions:
 * REWS_VERSION_MAJOR, REWS_VERSION_MINOR, REWS_VERSION_PATCH (numbers) and
 * REWS_COMMIT (a bare token such as 70788b5, stringised here, so no quoting is
 * needed on the MSBuild command line). Without them a build is marked 0.0.0
 * and "dev". Feeding them from /p:RewsVersion and /p:RewsCommit belongs to the
 * build files and the release workflow (F2), not to this header.
 *
 * Plain C preprocessor only, so rc.exe and cl.exe both accept it.
 */
#ifndef REWS_COMMON_VERSION_H
#define REWS_COMMON_VERSION_H

#ifndef REWS_VERSION_MAJOR
#define REWS_VERSION_MAJOR 0
#endif
#ifndef REWS_VERSION_MINOR
#define REWS_VERSION_MINOR 0
#endif
#ifndef REWS_VERSION_PATCH
#define REWS_VERSION_PATCH 0
#endif
#ifndef REWS_COMMIT
#define REWS_COMMIT dev
#endif

#define REWS_STRINGISE2(x) #x
#define REWS_STRINGISE(x) REWS_STRINGISE2(x)

#define REWS_PRODUCTVERSION REWS_VERSION_MAJOR, REWS_VERSION_MINOR, REWS_VERSION_PATCH, 0
#define REWS_PRODUCTVERSION_STR                                                                   \
    REWS_STRINGISE(REWS_VERSION_MAJOR) "." REWS_STRINGISE(REWS_VERSION_MINOR) "." REWS_STRINGISE( \
        REWS_VERSION_PATCH)
#define REWS_COMMIT_STR REWS_STRINGISE(REWS_COMMIT)
#define REWS_COMMENTS_STR "rews " REWS_PRODUCTVERSION_STR " (" REWS_COMMIT_STR ")"

#endif
