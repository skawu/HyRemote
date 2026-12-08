#ifndef HYOPTIONPARSING_P_H
#define HYOPTIONPARSING_P_H

#include <QString>

#include "../hyaccesstypes_p.h"

namespace HyRemote::detail {

// Launch-specification tokens shared by the two zero-code frontends.
//
// Generic (`hyremote:...`) and QPA (`delegate` parameters) accept the same
// boolean spellings and security-profile names. Keeping the mapping here makes
// the two routes one contract instead of two copies that can drift.
//
// Both functions modify the output only on success; a rejected token leaves the
// caller's previous value untouched, so a rejected field never partially
// commits a configuration.

inline bool parseBoolean(const QString &text, bool &value)
{
    const QString normalized = text.trimmed().toLower();
    if (normalized == QStringLiteral("1") || normalized == QStringLiteral("true")
        || normalized == QStringLiteral("on") || normalized == QStringLiteral("yes")) {
        value = true;
        return true;
    }
    if (normalized == QStringLiteral("0") || normalized == QStringLiteral("false")
        || normalized == QStringLiteral("off") || normalized == QStringLiteral("no")) {
        value = false;
        return true;
    }
    return false;
}

inline bool parseSecurityProfile(const QString &text, Runtime::SecurityProfile &profile)
{
    const QString normalized = text.trimmed().toLower();
    if (normalized == QStringLiteral("insecure")) {
        profile = Runtime::SecurityProfile::Insecure;
        return true;
    }
    if (normalized == QStringLiteral("authenticated")) {
        profile = Runtime::SecurityProfile::Authenticated;
        return true;
    }
    if (normalized == QStringLiteral("authenticated-encrypted")) {
        profile = Runtime::SecurityProfile::AuthenticatedEncrypted;
        return true;
    }
    return false;
}

} // namespace HyRemote::detail

#endif // HYOPTIONPARSING_P_H
