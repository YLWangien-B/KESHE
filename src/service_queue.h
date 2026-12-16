#pragma once

#include "model.h"
#include "shared_db.h"

enum QueueResult {
  QUEUE_OK = 0,
  QUEUE_FULL = 1,
  QUEUE_EMPTY = 2,
  QUEUE_DUP = 3,
  QUEUE_NO_DOCTOR = 4,
  QUEUE_NOT_FOUND = 5,
  QUEUE_FIRST_CALLED = 6,
  QUEUE_BAD_TICKET = 7,
  QUEUE_WRONG_DAY = 8,
  QUEUE_WRONG_PERIOD = 9,
};

// 一条环形队列保存全院签到，按医生、日期和班次取各自的先入先出视图。
class Queue {
 public:
  static bool matches(const Hospital& h, const Waiting& w, int doctor, int day = -1, int period = -1) {
    if (w.doctor != doctor) return false;
    const int index = h.waitingBooking(w);
    if (!ClinicCalendar::dated(day))
      return index < 0 || !ClinicCalendar::dated(h.bookings[index].day);
    return index >= 0 && h.bookings[index].day == day && h.bookings[index].slot == period;
  }

  static const Waiting* waitingFor(const Hospital& h, int booking) {
    if (booking < 0 || booking >= h.bookings.size() || !h.visits.checkedIn[booking]) return nullptr;
    const auto& b = h.bookings[booking];
    for (int i = 0; i < h.waiting.size(); ++i) {
      const auto& w = h.waiting.at(i);
      if (w.patient == b.patient && w.doctor == b.doctor && w.queueNo == h.datedVisits.queueNo[booking])
        return &w;
    }
    return nullptr;
  }

  static void expirePast(Hospital& h) {
    if (shared::demoClockAvailable()) return;
    const int today = ClinicCalendar::today();
    shared::Lock lock;
    bool changed = false;
    for (int i = 0; i < h.bookings.size(); ++i) {
      const int day = h.bookings[i].day;
      if (!h.visits.checkedIn[i] || !ClinicCalendar::dated(day) || day >= today) continue;
      h.withdrawCheckIn(i);
      h.bookingChanged(i);
      changed = true;
    }
    if (changed) shared::bump();
  }

  static QueueResult checkIn(Hospital& h, int patient, int doctor, int booking = -1) {
    shared::Lock lock;
    if (patient < 0 || patient >= h.patients.size() || doctor < 0 || doctor >= h.doctors.size())
      return QUEUE_NO_DOCTOR;
    if (booking >= h.bookings.size()) return QUEUE_BAD_TICKET;
    if (booking < 0) {
      // 字符界面保留无预约签到和教学周凭证。
      for (int i = 0; i < h.bookings.size(); ++i) {
        const auto& b = h.bookings[i];
        if (b.status == BOOKED && b.patient == patient && b.doctor == doctor && !ClinicCalendar::dated(b.day)) {
          booking = i;
          break;
        }
      }
    }

    int day = -1, period = -1;
    if (booking >= 0) {
      const auto& b = h.bookings[booking];
      if (b.status != BOOKED || b.patient != patient || b.doctor != doctor) return QUEUE_BAD_TICKET;
      if (!ClinicCalendar::currentVisit(b.day, b.slot))
        return b.day == ClinicCalendar::today() ? QUEUE_WRONG_PERIOD : QUEUE_WRONG_DAY;
      day = b.day;
      period = b.slot;
      if (h.visits.checkedIn[booking]) return QUEUE_DUP;
    }

    expirePast(h);
    if (h.waiting.full()) return QUEUE_FULL;
    if (indexOf(h, patient, doctor, day, period) >= 0) return QUEUE_DUP;
    append(h, patient, doctor, booking);
    if (booking >= 0) h.bookingChanged(booking);
    shared::bump();
    return QUEUE_OK;
  }

  static QueueResult callNext(Hospital& h, int doctor, int& patient, int day = -1, int period = -1) {
    shared::Lock lock;
    patient = -1;
    if (!ClinicCalendar::currentVisit(day, period)) return QUEUE_WRONG_PERIOD;
    for (int i = 0; i < h.waiting.size(); ++i) {
      auto& w = h.waiting.at(i);
      if (!matches(h, w, doctor, day, period)) continue;
      if (w.calledCount > 0) return QUEUE_FIRST_CALLED;
      ++w.calledCount;
      patient = w.patient;
      shared::logOp(shared::OP_CALL, patient, doctor, 0);
      shared::bump();
      return QUEUE_OK;
    }
    return QUEUE_EMPTY;
  }

  static QueueResult finish(Hospital& h, int patient, int doctor, int day = -1, int period = -1) {
    shared::Lock lock;
    if (!ClinicCalendar::currentVisit(day, period)) return QUEUE_WRONG_PERIOD;
    const int i = indexOf(h, patient, doctor, day, period);
    if (i < 0) return QUEUE_NOT_FOUND;
    const int booking = h.waitingBooking(h.waiting.at(i));
    h.waiting.removeAt(i);
    if (booking >= 0) {
      h.visits.checkedIn[booking] = false;
      h.datedVisits.queueNo[booking] = 0;
      if (h.bookings[booking].status == BOOKED) {
        h.bookings[booking].status = FINISHED;
        h.bookingChanged(booking);
      }
    }
    shared::logOp(shared::OP_FINISH, patient, doctor, 0);
    shared::bump();
    return QUEUE_OK;
  }

  static bool pass(Hospital& h, int patient, int doctor, int day = -1, int period = -1) {
    shared::Lock lock;
    if (!ClinicCalendar::currentVisit(day, period)) return false;
    const int i = indexOf(h, patient, doctor, day, period);
    if (i < 0) return false;
    auto& w = h.waiting.at(i);
    const bool requeued = w.calledCount >= kMaxPass;
    if (requeued) {
      const int booking = h.waitingBooking(w);
      h.waiting.removeAt(i);
      append(h, patient, doctor, booking);
    } else {
      ++w.calledCount;
    }
    shared::logOp(shared::OP_PASS, patient, doctor, requeued ? 1 : 0);
    shared::bump();
    return requeued;
  }

  static int positionOf(const Hospital& h, int patient, int doctor, int day = -1, int period = -1) {
    int pos = 0;
    for (int i = 0; i < h.waiting.size(); ++i) {
      const auto& w = h.waiting.at(i);
      if (!matches(h, w, doctor, day, period)) continue;
      ++pos;
      if (w.patient == patient) return pos;
    }
    return 0;
  }

  static int waitingAhead(const Hospital& h, int patient, int doctor, int day = -1, int period = -1) {
    int ahead = 0;
    for (int i = 0; i < h.waiting.size(); ++i) {
      const auto& w = h.waiting.at(i);
      if (!matches(h, w, doctor, day, period)) continue;
      if (w.patient == patient) return ahead;
      if (w.calledCount == 0) ++ahead;
    }
    return 0;
  }

  static int countOf(const Hospital& h, int doctor) {
    int n = 0;
    for (int i = 0; i < h.waiting.size(); ++i)
      if (matches(h, h.waiting.at(i), doctor)) ++n;
    return n;
  }

  static bool isWaiting(const Hospital& h, int patient, int doctor) {
    return indexOf(h, patient, doctor, -1, -1) >= 0;
  }

  static int queueNoOf(const Hospital& h, int patient, int doctor, int day = -1, int period = -1) {
    const int i = indexOf(h, patient, doctor, day, period);
    return i >= 0 ? h.waiting.at(i).queueNo : 0;
  }

 private:
  static void append(Hospital& h, int patient, int doctor, int booking) {
    int number = 1;
    for (int i = 0; i < h.waiting.size(); ++i) {
      const auto& w = h.waiting.at(i);
      if (w.doctor == doctor && w.queueNo >= number) number = w.queueNo + 1;
    }
    h.waiting.push({patient, doctor, number, 0});
    if (booking >= 0) {
      h.visits.checkedIn[booking] = true;
      h.datedVisits.queueNo[booking] = number;
    }
    shared::logOp(shared::OP_CHECKIN, patient, doctor, 0);
  }

  static int indexOf(const Hospital& h, int patient, int doctor, int day, int period) {
    for (int i = 0; i < h.waiting.size(); ++i) {
      const auto& w = h.waiting.at(i);
      if (w.patient == patient && matches(h, w, doctor, day, period)) return i;
    }
    return -1;
  }
};
