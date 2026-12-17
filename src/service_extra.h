/* =============================================================================
 *  service_extra.h  —  题目【扩展要求】四条的业务算法
 *
 *  扩展要求原文（《第1题 医院门诊预约与智能导诊系统.docx》）：
 *      1. 增加候诊队列实时管理功能，患者到达医院后可签到进入候诊队列，
 *         实时查看排队进度；                      → 见 service_queue.h（早已实现）
 *      2. 支持医生临时停诊或换班时自动通知已预约患者；→ 本文件的 StopClinic
 *      3. 增加患者评价功能，患者就诊后可对医生进行评价，
 *         在科室预约推荐时参考评分；              → 本文件的 Rating
 *      4. 实现科室之间的转诊推荐，当某科室号源紧张时推荐相近科室。
 *                                                → 本文件的 Referral
 *
 *  和 service.h / service_queue.h 一样，这里**只算不打印**：
 *  函数把结果用返回值或传出参数交出去，怎么显示由界面层决定。
 *  这样患者端与管理端可以各自用不同的方式呈现同一份计算结果。
 * ============================================================================= */
#pragma once

#include <cstdio>
#include <cstring>

#include "model.h"
#include "shared_db.h"

// =============================================================================
//  扩展 3：患者评价
//
//  数据结构上不需要新表：Doctor 里本来就有 rankSum（评分累计）与 rankCount
//  （评分人数），平均分 = rankSum / rankCount 是 O(1) 算出来的。
//  只需要在 Booking 上加一个 rated 标记，保证同一张预约只能评一次。
// =============================================================================
namespace Rating {

constexpr int kMinStars = 1;
constexpr int kMaxStars = 5;

// 提交一次评价。bookingIndex 是 h.bookings 里的下标。
// 成功返回 true；预约不存在、状态不是「已完成」、已经评过，都返回 false。
//
// 为什么要限定「已完成」：只有真的看过病才有资格评价，否则患者可以
// 随便刷分。就诊完成由管理端的「就诊完成」按钮触发（见 Queue::finish）。
inline bool submit(Hospital& h, int bookingIndex, int stars) {
  shared::Lock lock;
  if (bookingIndex < 0 || bookingIndex >= h.bookings.size()) return false;
  if (stars < kMinStars || stars > kMaxStars) return false;

  Booking& b = h.bookings[bookingIndex];
  if (b.status != FINISHED) return false;  // 没看完病不能评
  if (b.rated != 0) return false;          // 同一张预约只能评一次
  if (b.doctor < 0 || b.doctor >= h.doctors.size()) return false;

  Doctor& d = h.doctors[b.doctor];
  d.rankSum += stars;
  d.rankCount += 1;
  b.rated = 1;

  shared::logOp(shared::OP_RATE, b.patient, b.doctor, stars);
  shared::bump();
  return true;
}

// 平均分 ×10（整数）。无人评价返回 -1。
// 用整数是为了避免浮点比较：4.7 分存成 47，排序和显示都不会有精度问题。
inline int average10(const Doctor& d) {
  if (d.rankCount <= 0) return -1;
  return (d.rankSum * 10 + d.rankCount / 2) / d.rankCount;  // 四舍五入
}

// 把平均分写成 "4.7" 这种文本；无人评价写 "暂无评价"
inline void text(const Doctor& d, char* buf, int cap) {
  const int a = average10(d);
  if (a < 0)
    std::snprintf(buf, cap, "暂无评价");
  else
    std::snprintf(buf, cap, "%d.%d 分（%d 人）", a / 10, a % 10, d.rankCount);
}

}  // namespace Rating

// =============================================================================
//  扩展 3 的后半句：让评分**真正参与**医生推荐
//
//  题目原文：「患者就诊后可对医生进行评价，**在科室预约推荐时参考评分**」。
//  之前只做到"能评价、能显示"，排序完全没用它 —— 这一块补上。
//
//  关键的取舍（上一轮就说过）：**不能把评分混进科室得分**。
//  科室得分衡量"症状匹配度"（二部图边权和，1~5），评分衡量"医生好不好"（1~5），
//  两者数值范围一样但含义完全不同，直接相加会让"医生态度好"盖过"症状根本不匹配"，
//  推荐出无关科室。
//
//  正确做法是**分层**：
//      科室排序：仍然只看症状匹配（不变）
//      医生排序：评分 50% + 职称 30% + 余号 20%   ← 评分在这里起作用
//  这样两个维度各司其职，也符合真实挂号的逻辑：先定科室，再在科室内挑医生。
// =============================================================================
namespace DoctorRank {

// 职称的含金量（0..100）
inline int titleScore(const char* title) {
  if (title == nullptr) return 0;
  if (std::strcmp(title, "主任医师") == 0) return 100;
  if (std::strcmp(title, "副主任医师") == 0) return 75;
  if (std::strcmp(title, "主治医师") == 0) return 50;
  if (std::strcmp(title, "住院医师") == 0) return 25;
  return 0;
}

// rankQuality 内部用的分数（与上面同一套公式，只是不含号源项）
inline int rankQualityScore(const Hospital& h, int doctor) {
  if (doctor < 0 || doctor >= h.doctors.size()) return 0;
  const Doctor& d = h.doctors[doctor];
  const int avg10 = Rating::average10(d);
  const int rating = (avg10 < 0) ? 60 : (avg10 * 2);
  return (rating * 50 + titleScore(d.title) * 30) / 80;
}

// 综合推荐分 0..100。三项权重 50 / 30 / 20。
// 无人评价的医生评分项按 60 分算（中性，既不惩罚新医生，也不让他占便宜）。
inline int score(const Hospital& h, int doctor, int day, int slot) {
  if (doctor < 0 || doctor >= h.doctors.size()) return 0;
  const Doctor& d = h.doctors[doctor];

  const int avg10 = Rating::average10(d);          // 0..50（即 0.0~5.0 分）
  const int rating = (avg10 < 0) ? 60 : (avg10 * 2);  // 折算成 0..100

  const int title = titleScore(d.title);

  int freeScore = 0;
  if (h.hasSchedule(doctor, day, slot)) {
    const ScheduleSlot& s = h.scheduleAt(doctor, day, slot);
    if (!s.stopped && s.quota > 0) {
      const int left = s.quota - s.booked;
      freeScore = (left <= 0) ? 0 : (left * 100 / s.quota);
    }
  }

  return (rating * 50 + title * 30 + freeScore * 20) / 100;
}

// 把某科室在该时段的医生按综合推荐分降序写进 out（最多 cap 个），返回条数。
// **只列出该时段出诊且有余号的医生** —— 推荐一个约不上的医生等于没推荐。
// 只按「评分 + 职称」排序，不看号源 —— 用在还没选定时段的地方（比如导诊结果）。
// 权重仍按 50/30，归一化到这两项之和 80%，保证分数可比。
inline int rankQuality(const Hospital& h, int dept, int* out, int cap) {
  if (cap <= 0) return 0;
  int cnt = 0;
  for (int i = 0; i < h.doctors.size(); ++i) {
    if (h.doctors[i].dept != dept) continue;
    const Doctor& d = h.doctors[i];
    const int avg10 = Rating::average10(d);
    const int rating = (avg10 < 0) ? 60 : (avg10 * 2);
    const int sc = (rating * 50 + titleScore(d.title) * 30) / 80;  // 0..100

    int k = cnt;
    while (k > 0 && rankQualityScore(h, out[k - 1]) < sc) {
      if (k < cap) out[k] = out[k - 1];
      --k;
    }
    if (k < cap) out[k] = i;
    if (cnt < cap) ++cnt;
  }
  return cnt;
}

inline int rank(const Hospital& h, int dept, int day, int slot, int* out, int cap) {
  if (cap <= 0) return 0;
  int cnt = 0;
  for (int i = 0; i < h.doctors.size(); ++i) {
    if (h.doctors[i].dept != dept) continue;
    const auto s = h.scheduleAt(i, day, slot);
    if (!s.assigned || s.stopped || s.quota - s.booked <= 0) continue;  // 停诊或已满
    const int sc = score(h, i, day, slot);

    // 插入排序：按推荐分从大到小，同分按下标（保证次序稳定）
    int k = cnt;
    while (k > 0 && score(h, out[k - 1], day, slot) < sc) {
      if (k < cap) out[k] = out[k - 1];
      --k;
    }
    if (k < cap) out[k] = i;
    if (cnt < cap) ++cnt;
  }
  return cnt;
}

}  // namespace DoctorRank

// =============================================================================
//  扩展 2 的后半句：换班
//
// 排班操作使用打开编辑框时的版本号，防止拿旧界面覆盖另一端刚完成的预约。
namespace ScheduleOps {
enum Result { SAVED, INVALID, CHANGED, STOPPED, TOO_SMALL, CALENDAR_FULL };
inline Result setQuota(Hospital& h, int doctor, int day, int slot, int quota, int expectedVersion) {
  shared::Lock lock;
  if (doctor < 0 || doctor >= h.doctors.size() || !ClinicCalendar::editable(day) ||
      slot < 0 || slot > 1 || quota < 1 || quota > kMaxBook) return INVALID;
  const int dept = h.doctors[doctor].dept;
  if (dept < 0 || dept >= h.depts.size()) return INVALID;
  auto cell = h.scheduleAt(doctor, day, slot);
  if ((cell.assigned ? cell.version : -1) != expectedVersion) return CHANGED;
  if (cell.assigned && cell.stopped) return STOPPED;
  if (cell.assigned && cell.booked > quota) return TOO_SMALL;
  if (cell.assigned && cell.quota == quota) return SAVED;
  if (!cell.assigned) cell = ScheduleSlot{};
  cell.quota = quota;
  cell.assigned = true;
  if (!h.updateSchedule(doctor, day, slot, cell)) return CALENDAR_FULL;
  shared::logOp(shared::OP_QUOTA, -1, doctor, quota);
  shared::bump();
  return SAVED;
}
}  // namespace ScheduleOps

// 换班保留凭证。已完成的就诊仍占原医生的接诊量。
namespace Shift {

enum Result {
  SHIFT_OK = 0,
  SHIFT_NO_SLOT = -1,     // 原时段没排班
  SHIFT_BAD_TARGET = -2,  // 目标时段没排班/停诊/不存在
  SHIFT_SAME = -3,        // 换给同一个人
  SHIFT_CHANGED = -5,
  SHIFT_OTHER_DEPT = -6,
  SHIFT_NO_ROOM = -4,     // 目标时段余号不够放下这些预约
  SHIFT_CALENDAR_FULL = -7,
};

inline const char* resultText(int r) {
  switch (r) {
    case SHIFT_OK: return "换班成功";
    case SHIFT_NO_SLOT: return "原时段没有排班或已停诊";
    case SHIFT_BAD_TARGET: return "目标医生在该时段没有出诊（或已停诊）";
    case SHIFT_SAME: return "原医生与目标医生是同一个人";
    case SHIFT_CHANGED: return "原时段的预约或签到已变化，请核对后再换班";
    case SHIFT_OTHER_DEPT: return "换班仅限同科室医生，转诊由患者自行选择";
    case SHIFT_NO_ROOM: return "目标时段余号不足以接收这些预约";
    case SHIFT_CALENDAR_FULL: return "此演示已保存 28 个日期的排班变更，请另开一场隔离演示";
    default: return "未知错误";
  }
}

struct ShiftResult {
  int result = SHIFT_NO_SLOT;
  int moved = 0;  // 转移过去的预约条数
};

// 把 (fromDoctor, day, slot) 的坐诊医生换成 toDoctor。
inline ShiftResult transfer(Hospital& h, int fromDoctor, int day, int slot, int toDoctor,
                            int expectedVersion = -1) {
  ShiftResult r;
  shared::Lock lock;
  if (!ClinicCalendar::editable(day) || !h.hasSchedule(fromDoctor, day, slot) ||
      h.scheduleAt(fromDoctor, day, slot).stopped) return r;
  if (fromDoctor == toDoctor) {
    r.result = SHIFT_SAME;
    return r;
  }
  if (!h.hasSchedule(toDoctor, day, slot)) {
    r.result = SHIFT_BAD_TARGET;
    return r;
  }

  auto from = h.scheduleAt(fromDoctor, day, slot);
  auto to = h.scheduleAt(toDoctor, day, slot);
  if (expectedVersion >= 0 && from.version != expectedVersion) {
    r.result = SHIFT_CHANGED;
    return r;
  }
  if (h.doctors[fromDoctor].dept != h.doctors[toDoctor].dept) {
    r.result = SHIFT_OTHER_DEPT;
    return r;
  }
  if (to.stopped) {
    r.result = SHIFT_BAD_TARGET;
    return r;
  }

  // 数一数要带过去几条预约
  int count = 0;
  for (int i = 0; i < h.bookings.size(); ++i) {
    const Booking& b = h.bookings[i];
    if (b.doctor == fromDoctor && b.day == day && b.slot == slot && b.status == BOOKED) ++count;
  }
  if (to.quota - to.booked < count) {
    r.result = SHIFT_NO_ROOM;
    return r;
  }

  if (ClinicCalendar::dated(day) && h.calendarSlotForEdit(day) < 0) {
    r.result = SHIFT_CALENDAR_FULL;
    return r;
  }

  // 转移：预约记录的医生改掉
  for (int i = 0; i < h.bookings.size(); ++i) {
    Booking& b = h.bookings[i];
    if (b.doctor == fromDoctor && b.day == day && b.slot == slot && b.status == BOOKED) {
      const bool wasWaiting = h.withdrawCheckIn(i);
      h.recordChange(i, i, fromDoctor, toDoctor, wasWaiting);
      b.doctor = toDoctor;
      if (ClinicCalendar::dated(day)) h.bookingChanged(i);
      shared::logOp(shared::OP_SHIFT, b.patient, toDoctor, 0);
    }
  }

  to.booked += count;
  from.booked = from.booked >= count ? from.booked - count : 0;
  from.stopped = true;
  h.updateSchedule(toDoctor, day, slot, to);
  h.updateSchedule(fromDoctor, day, slot, from);

  shared::logOp(shared::OP_SHIFT, -1, toDoctor, count);
  shared::bump();

  r.result = SHIFT_OK;
  r.moved = count;
  return r;
}

}  // namespace Shift

// =============================================================================
//  字符界面和 Qt 共用同一套预约操作。
namespace BookingOps {

// 同一患者在同一时段是否已经有「已预约」的记录。
// 有则返回那条记录的凭证号（可直接拿去显示），没有返回 nullptr。
inline const char* sameSlotConflict(const Hospital& h, int patient, int day, int slot, int except = -1) {
  for (int i = 0; i < h.bookings.size(); ++i) {
    if (i == except) continue;
    const Booking& b = h.bookings[i];
    if (b.patient != patient) continue;
    if (b.status != BOOKED) continue;  // 取消/完成/被改约的不算冲突
    if (b.day == day && b.slot == slot) return b.ticket;
  }
  return nullptr;
}

enum Result { OK, INVALID, CONFLICT, STOPPED, FULL, TABLE_FULL, NOT_FOUND, NOT_ACTIVE };

struct Receipt {
  Result result = INVALID;
  Booking booking{};
  int left = 0;
  int index = -1;
};

// 在持锁期间创建记录，只有落表成功才消耗凭证号和余号。
inline int appendLocked(Hospital& h, int patient, int doctor, int day, int slot) {
  Booking b{};
  std::snprintf(b.ticket, sizeof(b.ticket), "TK%04d", h.ticketSeq + 1);
  b.patient = patient;
  b.doctor = doctor;
  b.day = day;
  b.slot = slot;
  b.status = BOOKED;
  const int index = h.bookings.push(b);
  if (index < 0) return -1;
  ++h.ticketSeq;
  h.bookingChanged(index, 1);
  return index;
}

// 调用者持锁并已校验患者和排班。这里统一处理冲突、余号和落表。
inline Receipt reserveLocked(Hospital& h, int patient, int doctor, int day, int slot, int except = -1) {
  Receipt r;
  const char* dup = sameSlotConflict(h, patient, day, slot, except);
  if (dup) {
    r.result = CONFLICT;
    std::snprintf(r.booking.ticket, sizeof(r.booking.ticket), "%s", dup);
  } else if (h.scheduleAt(doctor, day, slot).stopped) {
    r.result = STOPPED;
  } else if (h.remaining(doctor, day, slot) <= 0) {
    r.result = FULL;
  } else {
    const int index = appendLocked(h, patient, doctor, day, slot);
    if (index < 0) {
      r.result = TABLE_FULL;
      return r;
    }
    r.result = OK;
    r.index = index;
    r.booking = h.bookings[index];
    r.left = h.remaining(doctor, day, slot);
  }
  return r;
}

// replace 指定要改约的原凭证。先校验新号并入表，再释放旧号，失败不丢原预约。
inline Receipt create(Hospital& h, int patient, int doctor, int day, int slot,
                      int replace = -1, int expectedDoctor = -1) {
  shared::Lock lock;
  Receipt r;
  if (patient < 0 || patient >= h.patients.size() || !ClinicCalendar::editable(day) ||
      !h.hasSchedule(doctor, day, slot)) return r;
  if (replace >= 0) {
    r.result = NOT_ACTIVE;
    if (replace >= h.bookings.size()) return r;
    const Booking& old = h.bookings[replace];
    if (old.patient != patient || old.doctor != expectedDoctor || old.status != BOOKED ||
        (h.visits.checkedIn[replace] && (!ClinicCalendar::dated(old.day) || old.day >= ClinicCalendar::today())) ||
        old.doctor < 0 || old.doctor >= h.doctors.size() ||
        (!ClinicCalendar::dated(old.day) && !h.hasSchedule(old.doctor, old.day, old.slot)) ||
        h.doctors[old.doctor].dept != h.doctors[doctor].dept ||
        (doctor == old.doctor && day == old.day && slot == old.slot)) return r;
  }
  r = reserveLocked(h, patient, doctor, day, slot, replace);
  if (r.result != OK) return r;
  if (replace >= 0) {
    Booking& old = h.bookings[replace];
    h.withdrawCheckIn(replace);
    old.status = MOVED_BY_PATIENT;
    h.bookingChanged(replace, -1);
    shared::logOp(shared::OP_MOVE, patient, old.doctor, replace);
  }
  shared::logOp(shared::OP_BOOK, patient, doctor, r.index);
  shared::bump();
  return r;
}

inline const char* errorText(Result r) {
  switch (r) {
    case CONFLICT: return "该时段已有预约，请改选其他时段。";
    case STOPPED: return "该时段已停诊，请重新选择。";
    case FULL: return "该时段号源已满，请重新选择。";
    case TABLE_FULL: return "预约记录表已满，预约失败。";
    case NOT_FOUND: return "没有找到该凭证号。";
    case NOT_ACTIVE: return "原预约已变化或不满足操作条件，请刷新后重试。";
    default: return "患者不存在或该时段不出诊。";
  }
}

inline Receipt cancel(Hospital& h, int patient, const char* ticket, int expectedDoctor = -1,
                      bool allowDated = true) {
  shared::Lock lock;
  Receipt r;
  r.result = NOT_FOUND;
  for (int i = 0; i < h.bookings.size(); ++i) {
    Booking& b = h.bookings[i];
    if (b.patient != patient || std::strcmp(b.ticket, ticket) != 0 ||
        (!allowDated && ClinicCalendar::dated(b.day))) continue;
    if (b.status != BOOKED || (expectedDoctor >= 0 && b.doctor != expectedDoctor)) {
      r.result = NOT_ACTIVE;
      return r;
    }
    h.withdrawCheckIn(i);
    b.status = CANCELLED;
    h.bookingChanged(i, -1);
    r.result = OK;
    r.booking = b;
    r.left = h.remaining(b.doctor, b.day, b.slot);
    shared::logOp(shared::OP_CANCEL, patient, b.doctor, i);
    shared::bump();
    return r;
  }
  return r;
}

// 只确认打开通知列表时已展示的记录，期间新到的通知仍保持未读。
inline void acknowledge(Hospital& h, int patient, unsigned through) {
  shared::Lock lock;
  if (patient < 0 || patient >= h.patients.size() || through > h.visits.serial ||
      through <= h.visits.readThrough[patient]) return;
  h.visits.readThrough[patient] = through;
  shared::bump();
}

// 先按一周内的时间顺序，再按该时段医生综合分，返回可直接选中的候选项。
struct Choice { int doctor, day, slot; };
inline int choices(const Hospital& h, int patient, int dept, Choice* out, int cap,
                   int replace = -1, int firstDay = ClinicCalendar::today()) {
  if (dept < 0 || dept >= h.depts.size() || patient < 0 || patient >= h.patients.size() ||
      replace >= h.bookings.size() || !out || cap <= 0) return 0;
  if (replace >= 0 && (h.bookings[replace].patient != patient ||
      h.bookings[replace].status != BOOKED || h.visits.checkedIn[replace])) return 0;
  int count = 0;
  const int days = ClinicCalendar::dated(firstDay) ? ClinicCalendar::kDays : kMaxDay;
  for (int day = firstDay; day < firstDay + days; ++day) {
    for (int slot = 0; slot < 2; ++slot) {
      if (sameSlotConflict(h, patient, day, slot, replace)) continue;
      int docs[kMaxDoctor];
      const int n = DoctorRank::rank(h, dept, day, slot, docs, kMaxDoctor);
      for (int i = 0; i < n; ++i) {
        const int d = docs[i];
        if (replace >= 0) {
          const Booking& old = h.bookings[replace];
          if (old.doctor == d && old.day == day && old.slot == slot) continue;
        }
        out[count++] = {d, day, slot};
        if (count == cap) return count;
      }
    }
  }
  return count;
}

}  // namespace BookingOps

namespace StopClinic {

struct Preview {
  int clock = -1;
  int count = 0;
  int indices[kMaxBook]{};
};

inline bool affected(const Booking& b, int doctor, int day, int slot) {
  return b.status == BOOKED && b.doctor == doctor && b.day == day && b.slot == slot;
}

inline Preview preview(const Hospital& h, int doctor, int day, int slot) {
  shared::Lock lock;
  Preview result;
  const auto shift = h.scheduleAt(doctor, day, slot);
  if (!ClinicCalendar::editable(day) || !shift.assigned || shift.stopped ||
      (ClinicCalendar::dated(day) && h.calendarSlotForEdit(day) < 0)) return result;
  result.clock = h.versionClock;
  for (int i = 0; i < h.bookings.size(); ++i)
    if (affected(h.bookings[i], doctor, day, slot)) result.indices[result.count++] = i;
  return result;
}

inline int apply(Hospital& h, int doctor, int day, int slot, int expectedClock = -1) {
  shared::Lock lock;
  if ((expectedClock >= 0 && expectedClock != h.versionClock) || !ClinicCalendar::editable(day))
    return -1;
  auto shift = h.scheduleAt(doctor, day, slot);
  if (!shift.assigned || shift.stopped) return -1;
  shift.stopped = true;
  if (!h.updateSchedule(doctor, day, slot, shift)) return -1;

  int count = 0;
  for (int i = 0; i < h.bookings.size(); ++i) {
    auto& b = h.bookings[i];
    if (!affected(b, doctor, day, slot)) continue;
    const bool wasWaiting = h.withdrawCheckIn(i);
    b.status = STOPPED_PENDING;
    h.bookingChanged(i, -1);
    h.recordChange(i, BookingNotice::awaitingChoice, doctor, -1, wasWaiting);
    ++count;
  }
  shared::logOp(shared::OP_STOP, -1, doctor, count);
  shared::bump();
  return count;
}

struct Options {
  BookingOps::Choice sameTime[kMaxDoctor];
  BookingOps::Choice sameDoctor[ClinicCalendar::kDays * ClinicCalendar::kSlots];
  int sameTimeCount = 0;
  int sameDoctorCount = 0;
};

// 由调用者在锁内读取。停诊凭证不占用任何替代号源。
inline Options choices(const Hospital& h, const Booking& old) {
  Options result;
  if (old.status != STOPPED_PENDING || h.bookings.full()) return result;
  if (ClinicCalendar::editable(old.day) && !BookingOps::sameSlotConflict(h, old.patient, old.day, old.slot)) {
    int ranked[kMaxDoctor];
    const int count = DoctorRank::rank(h, h.doctors[old.doctor].dept, old.day, old.slot, ranked, kMaxDoctor);
    for (int i = 0; i < count; ++i)
      if (ranked[i] != old.doctor) result.sameTime[result.sameTimeCount++] = {ranked[i], old.day, old.slot};
  }

  const bool dated = ClinicCalendar::dated(old.day);
  const int start = dated ? ClinicCalendar::today() : 0;
  const int end = start + (dated ? ClinicCalendar::kDays : kMaxDay);
  for (int day = start; day < end; ++day) {
    for (int slot = 0; slot < ClinicCalendar::kSlots; ++slot) {
      if (day == old.day && slot == old.slot) continue;
      if (h.remaining(old.doctor, day, slot) > 0 && !BookingOps::sameSlotConflict(h, old.patient, day, slot))
        result.sameDoctor[result.sameDoctorCount++] = {old.doctor, day, slot};
    }
  }
  return result;
}

inline BookingOps::Receipt confirm(Hospital& h, int patient, int index, const BookingOps::Choice& choice) {
  shared::Lock lock;
  BookingOps::Receipt result;
  result.result = BookingOps::NOT_ACTIVE;
  if (index < 0 || index >= h.bookings.size()) return result;
  auto& old = h.bookings[index];
  if (old.patient != patient || old.status != STOPPED_PENDING) return result;

  result.result = BookingOps::INVALID;
  if (!ClinicCalendar::editable(choice.day) || !h.hasSchedule(choice.doctor, choice.day, choice.slot) ||
      ClinicCalendar::dated(choice.day) != ClinicCalendar::dated(old.day)) return result;
  const bool sameTime = choice.day == old.day && choice.slot == old.slot;
  if (choice.doctor == old.doctor ? sameTime :
      !sameTime || h.doctors[choice.doctor].dept != h.doctors[old.doctor].dept) return result;

  result = BookingOps::reserveLocked(h, patient, choice.doctor, choice.day, choice.slot);
  if (result.result != BookingOps::OK) return result;

  old.status = RESCHEDULED;
  h.bookingChanged(index);
  for (int i = h.visits.notices.size() - 1; i >= 0; --i) {
    auto& notice = h.visits.notices.at(i);
    if (notice.oldIndex != index || notice.newIndex != BookingNotice::awaitingChoice) continue;
    notice.newIndex = result.index;
    notice.toDoctor = choice.doctor;
    break;
  }
  shared::logOp(shared::OP_RESCHEDULE, patient, choice.doctor, result.index);
  shared::bump();
  return result;
}

// 恢复出诊只重新开放号源。停诊凭证仍需患者处理。
inline bool resume(Hospital& h, int doctor, int day, int slot) {
  shared::Lock lock;
  if (!ClinicCalendar::editable(day) || !h.hasSchedule(doctor, day, slot)) return false;
  auto s = h.scheduleAt(doctor, day, slot);
  if (!s.stopped) return false;

  s.stopped = false;
  if (!h.updateSchedule(doctor, day, slot, s)) return false;
  shared::logOp(shared::OP_RESUME, -1, doctor, 0);
  shared::bump();
  return true;
}

}  // namespace StopClinic

// =============================================================================
//  扩展 4：转诊推荐
//
//  「相近科室」的定义：两个科室在加权二部图上关联的症状重叠得多相似度就高。
//  用 Jaccard 系数：  相似度 = |A∩B| / |A∪B|
//
//  实测数据能验证这个定义是对的：
//      呼吸内科 ↔ 儿科       共同症状 咳嗽、气短   → 2/4 = 50%（最相近）
//      心血管内科 ↔ 呼吸内科  共同症状 气短        → 1/5 = 20%
//  呼吸内科和儿科确实最像（都是呼吸道疾病），符合医学常识。
//
//  为什么用 Jaccard 而不是「共同症状数」：不除以并集的话，
//  症状特别多的科室会跟谁都显得相近，这是错误的。
// =============================================================================
namespace Referral {

// 两个科室的症状相似度，返回 0..100 的百分数
inline int similarity(const Hospital& h, int a, int b) {
  if (a == b) return 100;
  const BipartiteGraph& g = h.symptomGraph;
  if (a < 0 || a >= g.departmentCount()) return 0;
  if (b < 0 || b >= g.departmentCount()) return 0;

  int intersection = 0;
  int unionSize = 0;

  // a 关联的症状：并集先全算进去，同时数交集
  for (int e = g.firstSymptomOf(a); e != -1; e = g.nextSymptomEdge(e)) {
    ++unionSize;
    if (g.weightOf(g.edgeSymptom(e), b) > 0) ++intersection;
  }
  // b 独有的症状（a 没有的）只增加并集
  for (int e = g.firstSymptomOf(b); e != -1; e = g.nextSymptomEdge(e)) {
    if (g.weightOf(g.edgeSymptom(e), a) == 0) ++unionSize;
  }

  if (unionSize == 0) return 0;
  return intersection * 100 / unionSize;
}

// 某科室在某时段的总余号（该科室所有出诊医生相加）
inline int freeSlots(const Hospital& h, int dept, int day, int slot) {
  int total = 0;
  for (int i = 0; i < h.doctors.size(); ++i) {
    if (h.doctors[i].dept != dept) continue;
    if (!h.hasSchedule(i, day, slot)) continue;
    total += h.remaining(i, day, slot);
  }
  return total;
}

// 某科室在某时段的总号源（分母，用来算紧张度）
inline int totalQuota(const Hospital& h, int dept, int day, int slot) {
  int total = 0;
  for (int i = 0; i < h.doctors.size(); ++i) {
    if (h.doctors[i].dept != dept) continue;
    if (!h.hasSchedule(i, day, slot)) continue;
    total += h.scheduleAt(i, day, slot).quota;
  }
  return total;
}

// 紧张度：0 = 充足，1 = 紧张（余号 < 20%），2 = 已满或全部停诊
inline int tightness(const Hospital& h, int dept, int day, int slot) {
  const int freeCount = freeSlots(h, dept, day, slot);
  if (freeCount <= 0) return 2;
  const int quota = totalQuota(h, dept, day, slot);
  if (quota <= 0) return 2;
  if (freeCount * 5 < quota) return 1;  // 余号不到两成
  return 0;
}

// 给 dept 找最相近的其它科室，按相似度降序写进 out（最多 cap 个）。
// **只返回在该时段还有号的科室** —— 号也满了的科室推荐了没用。
// 返回条数。
inline int recommend(const Hospital& h, int dept, int day, int slot, int* out, int cap) {
  const int n = h.depts.size();
  if (n <= 0 || cap <= 0) return 0;

  // 科室数最多 16 个，用两个定长数组做**插入排序**即可 —— 不申请内存，
  // 而且科室很少，O(n²) 完全够。相似度与科室下标同步移动，保证一一对应。
  int sim[16];   // 相似度
  int ids[16];   // 对应的科室下标
  int cnt = 0;

  for (int d = 0; d < n && d < 16; ++d) {
    if (d == dept) continue;
    if (freeSlots(h, d, day, slot) <= 0) continue;  // 没号的不推荐
    const int s = similarity(h, dept, d);
    if (s <= 0) continue;  // 没有共同症状不能作为相近科室推荐

    // 从后往前找插入位置（按相似度从大到小）
    int k = cnt;
    while (k > 0 && sim[k - 1] < s) {
      sim[k] = sim[k - 1];
      ids[k] = ids[k - 1];
      --k;
    }
    sim[k] = s;
    ids[k] = d;
    if (cnt < 16) ++cnt;
  }

  const int m = (cnt < cap) ? cnt : cap;
  for (int i = 0; i < m; ++i) out[i] = ids[i];
  return m;
}

}  // namespace Referral

// =============================================================================
//  健壮性：数据一致性自检（自选功能）
//
//  为什么需要它：两个程序通过共享内存同时改数据，一旦某次写入撞上崩溃、
//  或者哪段代码忘了同步维护 slot.booked，数据就会"看着能跑，数字对不上"。
//  更糟的是这种不一致不会报错 —— 它只是让余号慢慢算错，直到某天
//  号被约光了却还有人能约上（超卖），或者明明有号却约不上。
//
//  这个自检把「应该成立的等式」逐条核对一遍：
//      slot.booked == 该时段状态为「已预约」的记录条数
//  另外检查所有下标引用是否有效（指向不存在的医生/患者就是脏数据）。
//
//  它只读不写，可以在任何时候安全调用。
// =============================================================================
namespace Health {

struct Report {
  int totalBookings = 0;   // 预约表总条数
  int activeBookings = 0;  // 其中状态为「已预约」的
  int conflicts = 0;       // 同一患者同时段有多张有效预约
  int overQuota = 0;       // 已用号源超出接诊上限
  int slotUnder = 0;       // booked **小于**预约表条数的时段数 —— 危险，可能超卖
  int slotOver = 0;        // booked 大于预约表条数 —— 多半是数据文件自带的初始已约数
  int badBooking = 0;      // 指向不存在的医生/患者/时段的预约条数
  int badWaiting = 0;      // 候诊队列里指向不存在的患者/医生的条数
  int negativeBooked = 0;  // booked 出现负数的时段数（不该发生）
  int nearCapacity = 0;    // 已用超过 90% 容量的表数

  // 只有「会算错号」的问题才算不一致。
  // slotOver 不计入：数据文件本来就带初始已约数（医院已有的预约记录不在本系统里），
  // 那种情况 booked 大于预约表条数是正常的。
  bool ok() const {
    return !slotUnder && !badBooking && !badWaiting && !negativeBooked && !conflicts && !overQuota;
  }
};

inline Report check(const Hospital& h) {
  Report r;
  r.totalBookings = h.bookings.size();
  bool taken[kMaxPatient][kMaxDay][2]{};

  // 实际「已预约」的条数，按 (医生, 日期, 时段) 分开计数。
  // 上限是 kMaxDoctor × kMaxDay × 2 个时段 = 64 × 7 × 2 = 896 个 int，约 3.5 KB，
  // 放在栈上没问题（数据总库本身才不在栈上）。
  int expect[kMaxDoctor][kMaxDay][2];
  for (int d = 0; d < kMaxDoctor; ++d)
    for (int day = 0; day < kMaxDay; ++day)
      for (int s = 0; s < 2; ++s) expect[d][day][s] = 0;

  for (int i = 0; i < h.bookings.size(); ++i) {
    const Booking& b = h.bookings[i];
    if (b.patient < 0 || b.patient >= h.patients.size()) {
      ++r.badBooking;
      continue;
    }
    if (b.doctor < 0 || b.doctor >= h.doctors.size()) {
      ++r.badBooking;
      continue;
    }
    if (!ClinicCalendar::validDay(b.day) || b.slot < 0 || b.slot >= ClinicCalendar::kSlots) {
      ++r.badBooking;
      continue;
    }
    if (ClinicCalendar::dated(b.day)) {
      if (b.status == BOOKED) {
        ++r.activeBookings;
        if (BookingOps::sameSlotConflict(h, b.patient, b.day, b.slot, i)) ++r.conflicts;
      }
      if ((b.status == BOOKED || b.status == FINISHED) && ClinicCalendar::editable(b.day)) {
        const auto s = h.scheduleAt(b.doctor, b.day, b.slot);
        if (!s.assigned) ++r.badBooking;
        else if (s.booked > s.quota) ++r.overQuota;
      }
      continue;
    }
    if (b.status == BOOKED) {
      ++r.activeBookings;
      bool& busy = taken[b.patient][b.day][b.slot];
      if (busy) ++r.conflicts;
      busy = true;
    }
    if (b.status == BOOKED || b.status == FINISHED) {
      if (!h.hasSchedule(b.doctor, b.day, b.slot)) ++r.badBooking;
      ++expect[b.doctor][b.day][b.slot];
    }
  }

  // 逐槽核对
  for (int d = 0; d < h.doctors.size(); ++d) {
    for (int day = 0; day < kMaxDay; ++day) {
      for (int s = 0; s < 2; ++s) {
        // 未排班的时段不参与核对 —— 那些格子的数据本来就没有意义，
        // 拿它们比 booked 会误报「负余号」。
        if (!h.hasSchedule(d, day, s)) continue;
        const ScheduleSlot& slot = h.doctors[d].schedule.slot(day, s);
        if (slot.booked > slot.quota) ++r.overQuota;
        if (slot.booked < 0) {
          ++r.negativeBooked;
          continue;
        }
        if (slot.booked < expect[d][day][s])
          ++r.slotUnder;  // 系统以为还有号，其实已经被约走了 —— 会超卖
        else if (slot.booked > expect[d][day][s])
          ++r.slotOver;   // 数据文件自带的初始已约数，属正常
      }
    }
  }

  // 候诊队列的下标有效性
  for (int i = 0; i < h.waiting.size(); ++i) {
    const Waiting& w = h.waiting.at(i);
    if (w.patient < 0 || w.patient >= h.patients.size()) ++r.badWaiting;
    else if (w.doctor < 0 || w.doctor >= h.doctors.size()) ++r.badWaiting;
  }

  for (int i = 0; i < h.bookings.size(); ++i) {
    if (!h.visits.checkedIn[i]) continue;
    const auto& b = h.bookings[i];
    bool found = false;
    for (int j = 0; j < h.waiting.size(); ++j) {
      const auto& w = h.waiting.at(j);
      if (w.queueNo == h.datedVisits.queueNo[i] && w.patient == b.patient && w.doctor == b.doctor) {
        found = true;
        break;
      }
    }
    if (!found || b.status != BOOKED) ++r.badWaiting;
  }

  // 容量接近上限的表（装满了再往里 push 会静默丢记录，值得提前提醒）
  struct { int used; int cap; } tables[] = {
      {h.depts.size(), kMaxDept},       {h.doctors.size(), kMaxDoctor},
      {h.patients.size(), kMaxPatient}, {h.bookings.size(), kMaxBook},
      {h.rooms.size(), kMaxRoom},
      {h.symptomGraph.symptomCount(), BipartiteGraph::kMaxSymptoms},
      {h.waiting.size(), kMaxWaiting},
  };
  for (int i = 0; i < static_cast<int>(sizeof(tables) / sizeof(tables[0])); ++i) {
    if (tables[i].cap > 0 && tables[i].used * 10 >= tables[i].cap * 9) ++r.nearCapacity;
  }

  return r;
}

// 按预约表把每个时段的 booked 重新算一遍并写回。返回修正的槽数。
//
// 什么时候用：自检报告「余额对不上」的时候。把 booked 当成派生值重算，
// 是唯一能自动恢复的办法 —— 因为预约表是**事实**，booked 只是它的计数缓存。
// 修正后递增版本号，让此前读到余号的界面信息作废。
//
// 注意：这会把 booked 覆盖成「按预约表算出来的值」，所以只在确认不一致时用。
inline int repair(Hospital& h) {
  shared::Lock lock;

  int expect[kMaxDoctor][kMaxDay][2];
  for (int d = 0; d < kMaxDoctor; ++d)
    for (int day = 0; day < kMaxDay; ++day)
      for (int s = 0; s < 2; ++s) expect[d][day][s] = 0;

  for (int i = 0; i < h.bookings.size(); ++i) {
    const Booking& b = h.bookings[i];
    if (b.status != BOOKED && b.status != FINISHED) continue;
    if (b.doctor < 0 || b.doctor >= h.doctors.size()) continue;
    if (b.day < 0 || b.day >= kMaxDay || b.slot < 0 || b.slot >= 2) continue;
    ++expect[b.doctor][b.day][b.slot];
  }

  // 只修「少算」的方向（booked < 预约表）。
  // booked 偏大时不能往下抹 —— 那可能是数据文件里自带的初始已约数，
  // 抹掉就等于凭空多放号出来。
  int fixed = 0;
  for (int d = 0; d < h.doctors.size(); ++d) {
    for (int day = 0; day < kMaxDay; ++day) {
      for (int s = 0; s < 2; ++s) {
        if (!h.hasSchedule(d, day, s)) continue;
        ScheduleSlot& slot = h.doctors[d].schedule.slot(day, s);
        if (slot.booked < expect[d][day][s]) {
          slot.booked = expect[d][day][s];
          slot.version = ++h.versionClock;
          ++fixed;
        }
      }
    }
  }
  if (fixed > 0) {
    shared::logOp(shared::OP_REPAIR, -1, -1, fixed);
    shared::bump();
  }
  return fixed;
}

}  // namespace Health

// =============================================================================
//  新增功能：登记患者 / 医生
//
//  原来数据只能从 data\*.txt 装载，运行期没法加人 —— 医院来了新患者、
//  新医生入职，只能改文本文件再重启。这里补上运行期登记。
//
//  两条路都要走，缺一不可：
//    ① 写进内存里的表（并把编号索引补上，否则 findPatient/findDoctor 查不到）
//    ② 追加一行到 data\patients.txt / data\doctors.txt
//       否则删掉 state.bin 重新装载时，新登记的人就没了。
//
//  整个过程在跨进程锁里完成：两端同时登记不能撞号。
// =============================================================================
namespace Registry {

enum Result {
  REG_OK = 0,
  REG_DUP_CODE = -1,   // 编号已存在
  REG_FULL = -2,       // 表已满
  REG_EMPTY = -3,      // 必填项为空
  REG_BAD_DEPT = -4,   // 科室不存在
  REG_BAD_ROOM = -5,   // 房间不存在
  REG_BAD_FIELD = -7,
  REG_TOO_LONG = -8,
  REG_IO = -9,
  REG_BAD_TITLE = -6,  // 职称不在允许范围内
};

// 把结果码翻译成一句能直接显示的话
inline const char* resultText(int r) {
  switch (r) {
    case REG_OK: return "成功";
    case REG_DUP_CODE: return "编号已存在";
    case REG_FULL: return "记录数已达容量上限，请先在 model.h 里调大容量后重新编译";
    case REG_EMPTY: return "编号、姓名等必填项不能为空";
    case REG_BAD_DEPT: return "科室不存在";
    case REG_BAD_ROOM: return "请选择本科室诊室或备用诊室";
    case REG_BAD_FIELD: return "编号不能含空格或以 # 开头，字段中不能出现 |、换行或制表符";
    case REG_TOO_LONG: return "请缩短输入（UTF-8 字节上限：编号 7，姓名和电话 15，擅长领域 47）";
    case REG_IO: return "未能保存登记，请检查人员文件是否存在、可写且磁盘有可用空间";
    case REG_BAD_TITLE: return "职称必须是：主任医师 / 副主任医师 / 主治医师 / 住院医师";
    default: return "未知错误";
  }
}

inline int validateFields(const char* code, const char* name, const char* extra, size_t maxExtra) {
  if (!code || !*code || !name || !*name || std::strspn(name, " \t") == std::strlen(name))
    return REG_EMPTY;
  if (*code == '#' || std::strpbrk(code, " |\t\r\n") || std::strpbrk(name, "|\t\r\n") ||
      (extra && std::strpbrk(extra, "|\t\r\n"))) return REG_BAD_FIELD;
  if (std::strlen(code) >= sizeof(Patient::code) || std::strlen(name) >= sizeof(Patient::name) ||
      (extra && std::strlen(extra) >= maxExtra)) return REG_TOO_LONG;
  return REG_OK;
}

// 登记必须写回已经存在的人员表。没有行尾换行的旧表也要单独起一行。
inline bool appendLineToFile(const char* dataDir, const char* fileName, const char* line) {
  if (!dataDir || !*dataDir) return false;
  char path[512];
  const int n = std::snprintf(path, sizeof(path), "%s/%s", dataDir, fileName);
  if (n < 0 || n >= static_cast<int>(sizeof(path))) return false;
  std::FILE* f = std::fopen(path, "r+b");
  if (!f) return false;
  bool ok = std::fseek(f, 0, SEEK_END) == 0;
  const long size = ok ? std::ftell(f) : -1;
  ok = size >= 0;
  bool newline = false;
  if (size > 0) {
    const int last = std::fseek(f, -1, SEEK_END) == 0 ? std::fgetc(f) : EOF;
    ok = last != EOF && std::fseek(f, 0, SEEK_END) == 0;
    newline = last != '\n';
  }
  ok = ok && std::fprintf(f, "%s%s\n", newline ? "\n" : "", line) >= 0 && std::fflush(f) == 0;
  return std::fclose(f) == 0 && ok;
}

// 登记患者。phone 允许为空（医院不强制留电话）。
inline int addPatient(Hospital& h, const char* dataDir, const char* code, const char* name,
                      const char* phone) {
  const int valid = validateFields(code, name, phone, sizeof(Patient::phone));
  if (valid != REG_OK) return valid;

  shared::Lock lock;

  if (h.findPatient(code) >= 0) return REG_DUP_CODE;
  if (h.patients.full()) return REG_FULL;

  Patient p{};
  std::snprintf(p.code, sizeof(p.code), "%s", code);
  std::snprintf(p.name, sizeof(p.name), "%s", name);
  std::snprintf(p.phone, sizeof(p.phone), "%s", phone != nullptr ? phone : "");

  char line[128];
  std::snprintf(line, sizeof(line), "%s|%s|%s", p.code, p.name, p.phone);
  if (!appendLineToFile(dataDir, "patients.txt", line)) return REG_IO;
  const int idx = h.patients.push(p);  // 仍持有锁，容量已检查
  h.patientIndex.put(h.patients[idx].code, idx);

  shared::logOp(shared::OP_ADD_PATIENT, h.patients.size() - 1, -1, 0);
  shared::bump();
  return REG_OK;
}

// 登记医生。deptName 传科室名（界面里选的是名字，比编号好认）。
// roomCode 传房间编号；传空表示暂不安排诊室。
inline int addDoctor(Hospital& h, const char* dataDir, const char* code, const char* name,
                     const char* deptName, const char* title, const char* skill,
                     const char* roomCode) {
  const int valid = validateFields(code, name, skill, sizeof(Doctor::skill));
  if (valid != REG_OK) return valid;

  shared::Lock lock;

  if (h.findDoctor(code) >= 0) return REG_DUP_CODE;
  if (h.doctors.full()) return REG_FULL;

  const int dept = h.findDeptByName(deptName != nullptr ? deptName : "");
  if (dept < 0) return REG_BAD_DEPT;

  // 职称限定在这四种，界面上是下拉框，但业务层也要自己校验一遍
  static const char* kTitles[] = {"主任医师", "副主任医师", "主治医师", "住院医师"};
  bool titleOk = false;
  for (int i = 0; i < 4; ++i)
    if (title != nullptr && std::strcmp(title, kTitles[i]) == 0) titleOk = true;
  if (!titleOk) return REG_BAD_TITLE;

  int room = -1;
  if (roomCode != nullptr && roomCode[0] != '\0') {
    room = h.findRoom(roomCode);
    if (!h.isClinic(room) || (h.rooms[room].dept >= 0 && h.rooms[room].dept != dept)) return REG_BAD_ROOM;
  }

  Doctor d{};
  std::snprintf(d.code, sizeof(d.code), "%s", code);
  std::snprintf(d.name, sizeof(d.name), "%s", name);
  d.dept = dept;
  std::snprintf(d.title, sizeof(d.title), "%s", title);
  std::snprintf(d.skill, sizeof(d.skill), "%s", skill != nullptr ? skill : "");
  d.room = room;
  d.rankSum = 0;
  d.rankCount = 0;
  d.schedule.clear();  // 新医生默认不排班，由排班页/排班数据决定

  char line[256];
  std::snprintf(line, sizeof(line), "%s|%s|%s|%s|%s|%s", d.code, d.name,
                h.depts[dept].code, d.title, d.skill,
                room >= 0 ? h.rooms[room].code : "");
  if (!appendLineToFile(dataDir, "doctors.txt", line)) return REG_IO;
  const int idx = h.doctors.push(d);
  h.doctorIndex.put(h.doctors[idx].code, idx);

  shared::logOp(shared::OP_ADD_DOCTOR, -1, h.doctors.size() - 1, 0);
  shared::bump();
  return REG_OK;
}

}  // namespace Registry
