#pragma once

#include "shared_db.h"

namespace qt {

enum class AppRole { Patient, Admin, Doctor };

AppRole appRole();
inline bool isAdmin() { return appRole() == AppRole::Admin; }
inline bool isPatient() { return appRole() == AppRole::Patient; }
inline bool isDoctor() { return appRole() == AppRole::Doctor; }

const char* roleName();
shared::PeerRole sharedRole();
bool pageEnabled(int page);

}  // namespace qt
