#pragma once

#include <ctime>

namespace shared {
bool demoClockAvailable();
int demoClockKey();
}


namespace ClinicCalendar {

constexpr int kDays = 28;
constexpr int kSlots = 2;
constexpr int kFirstDate = 7;  // 0..6 留给字符界面的教学周
constexpr int kEpochThursday = 3;

inline bool dated(int day) { return day >= kFirstDate; }
inline bool validDay(int day) { return day >= 0 && day < 3000000; }
inline int weekday(int day) { return dated(day) ? (day - kFirstDate + kEpochThursday) % 7 : day; }

// 自动化检查固定独立样例的日期。正常程序始终使用本机日期。
inline int testDay = 0;

inline int localDay() {
  if (testDay) return testDay;
  const std::time_t now = std::time(nullptr);
  const auto* local = std::localtime(&now);
  if (!local) return kFirstDate;
  const int year = local->tm_year + 1900;
  const auto leaps = [](int y) { return y / 4 - y / 100 + y / 400; };
  return kFirstDate + (year - 1970) * 365 + leaps(year - 1) - leaps(1969) + local->tm_yday;
}

inline int today() {
  const int key = shared::demoClockKey();
  return key > 0 ? (key - 1) / kSlots : localDay();
}

inline int demoPeriod() {
  const int key = shared::demoClockKey();
  return key > 0 ? (key - 1) % kSlots : -1;
}

inline bool currentVisit(int day, int period) {
  if (!dated(day)) return true;
  const int key = shared::demoClockKey();
  if (key == 0) return day == localDay();
  return day == (key - 1) / kSlots && period == (key - 1) % kSlots;
}

inline bool editable(int day) {
  if (!validDay(day)) return false;
  if (!dated(day)) return true;
  const int start = today();
  return day >= start && day < start + kDays;
}

inline int nextWeekday(int start, int day) { return start + (day - weekday(start) + 7) % 7; }

}  // namespace ClinicCalendar
