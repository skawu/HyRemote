#ifndef HYREMOTE_REMOTEACCESS_EXPORT_H
#define HYREMOTE_REMOTEACCESS_EXPORT_H

/* qmake-entry export contract.
 *
 * The CMake entry generates this header with generate_export_header(); the
 * qmake entry installs this checked-in file so both entries expose the same
 * HYREMOTE_REMOTEACCESS_EXPORT macro. Keep the macro names and the
 * hyremote_remoteaccess_EXPORTS build define in sync with CMake.
 */
#ifdef HYREMOTE_REMOTEACCESS_STATIC_DEFINE
#  define HYREMOTE_REMOTEACCESS_EXPORT
#  define HYREMOTE_REMOTEACCESS_NO_EXPORT
#else
#  ifndef HYREMOTE_REMOTEACCESS_EXPORT
#    ifdef hyremote_remoteaccess_EXPORTS
#      define HYREMOTE_REMOTEACCESS_EXPORT __declspec(dllexport)
#    else
#      define HYREMOTE_REMOTEACCESS_EXPORT __declspec(dllimport)
#    endif
#  endif

#  ifndef HYREMOTE_REMOTEACCESS_NO_EXPORT
#    define HYREMOTE_REMOTEACCESS_NO_EXPORT
#  endif
#endif

#ifndef HYREMOTE_REMOTEACCESS_DEPRECATED
#  define HYREMOTE_REMOTEACCESS_DEPRECATED __declspec(deprecated)
#endif

#ifndef HYREMOTE_REMOTEACCESS_DEPRECATED_EXPORT
#  define HYREMOTE_REMOTEACCESS_DEPRECATED_EXPORT HYREMOTE_REMOTEACCESS_EXPORT HYREMOTE_REMOTEACCESS_DEPRECATED
#endif

#ifndef HYREMOTE_REMOTEACCESS_DEPRECATED_NO_EXPORT
#  define HYREMOTE_REMOTEACCESS_DEPRECATED_NO_EXPORT HYREMOTE_REMOTEACCESS_NO_EXPORT HYREMOTE_REMOTEACCESS_DEPRECATED
#endif

#endif
