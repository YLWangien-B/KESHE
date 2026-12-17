/* =============================================================================
 *  model.h  —  数据模型与数据总库
 *
 *  设计原则（课设够用即可，不追求与现实完全一致，可为了简化代码对模型做简化）：
 *    1) 全部实体都是「定长记录」，只存数据不存指针，可以整体拷贝；
 *    2) 实体之间用「下标」互相引用，不用指针；
 *    3) 全部表的容量在编译期由常量确定，运行期不申请内存；
 *    4) 路网扁平化：把各楼各层的房间统一编成一张顶点表，不做「楼->层->房间」的
 *       多级嵌套——多级结构会让最短路算法要跨层查找，代码显著变长而收益很小。
 *
 *  排班、症状与科室的关联这两处按题目实现提示来组织：
 *    · 排班用二维数组，按日期和时段索引（提示第 3 条）——见 Doctor::schedule
 *    · 症状与科室的关联用带权二部图（提示第 1 条）——见 Hospital::symptomGraph
 * ========================================================================== */
#pragma once

#include "clinic_calendar.h"
#include "ds.h"

// ------------------------------- 容量上限 -------------------------------
constexpr int kMaxDept = 16;     // 科室数
constexpr int kMaxDoctor = 64;   // 医生数
constexpr int kMaxPatient = 128; // 患者数
constexpr int kMaxBook = 256;    // 预约记录数
constexpr int kMaxDay = 7;       // 排班天数（一周）
constexpr int kMaxRoom = 64;     // 房间数（含楼梯口、电梯口）
constexpr int kMaxFloor = 4;     // 楼层数

constexpr int kMaxWaiting = 64;  // 候诊队列长度（全院共用一条队列）
constexpr int kMaxPass = 2;      // 叫号后没人来，记满这个次数就重新排到队尾

// ================================ 科室 ================================
// 注意：这类字段的长度要按 UTF-8 算——一个汉字占 3 字节。
//       例如「门诊楼1层心血管内科诊室」是 11×3 = 33 字节，短的数组会把它截断，
//       显示出来就成了半个汉字。凡是装中文名称的字段都留足余量。
//
// 症状与科室的关联不在这里存：题目提示第 1 条要求用加权二部图表示，
// 因此关联关系集中在 Hospital::symptomGraph 里，科室只保留一句描述文本。
struct Department {
  char code[8];           // 编号，如 K01
  char name[24];          // 名称，如 心血管内科
  char location[40];      // 位置，如 门诊楼1层东侧
  char description[120];  // 科室描述，里面写出常见症状，供导诊时与患者症状匹配
};

// ================================ 医生 ================================
// 排班按题目提示第 3 条用二维数组存，按「日期 × 时段」索引。
// 放在医生记录里，就是「每位医生一张排班表」，查询时下标直接就是主键。
struct Doctor {
  char code[8];
  char name[16];
  int dept;        // 所属科室下标
  char title[16];  // 职称：主任医师 / 副主任医师 / 主治医师 / 住院医师
  char skill[48];  // 擅长领域
  int room;        // 出诊房间下标
  int rankSum;     // 患者评分累计（扩展功能：评价）
  int rankCount;   // 评分人数

  ScheduleTable<kMaxDay, kMaxSlot> schedule;  // 排班二维数组：日期 × 时段（4 个时段中目前只用前 2 个）
};

// ================================ 房间 ================================
// 房间是路网的一个顶点。楼梯口、电梯口也登记为房间，因此它们天然参与寻路。
struct Room {
  char code[8];   // 编号，全局唯一，如 RA101
  char name[64];  // 名称，如 门诊楼1层心血管内科诊室（33 字节 + 余量）
  int floor;      // 所在楼层，0 起
  int dept;       // 所属科室下标，-1 表示公共设施（楼梯、电梯）
  int node;       // 在路网中的顶点号
};

// ================================ 患者与预约 ================================
struct Patient {
  char code[8];
  char name[16];
  char phone[16];
};

// 预约状态
//   BOOKED          已预约，等待就诊
//   FINISHED        已完成（管理端点「就诊完成」时置上）—— 只有这种状态才能评价
//   CANCELLED       患者自己取消的
//   STOPPED_CANCEL  因医生停诊被取消，且没找到可改约的时段（需患者自己重约）
//   RESCHEDULED     停诊改约已完成，新号源另有一张凭证
//   STOPPED_PENDING 原预约因停诊失效，等患者确认替代号源
enum BookStatus {
  BOOKED = 0,
  FINISHED = 1,
  CANCELLED = 2,
  STOPPED_CANCEL = 3,
  RESCHEDULED = 4,
  MOVED_BY_PATIENT = 5,  // 患者主动改约，原凭证留档
  STOPPED_PENDING = 6,
};

struct Booking {
  char ticket[16];  // 预约凭证号，如 TK0001
  int patient;
  int doctor;
  int day;  // 0..6 为旧教学周，其余为实际日期的日序
  int slot;
  int status;
  int rated;  // 是否已评价（0/1）。一张预约只能评一次 —— 扩展要求第 3 条
};

// ================================ 候诊队列 ================================
// 患者到院签到后按顺序排队，医生依次叫号。
// 队列里只记「谁在排、排到几号、叫过几次」，其余信息通过下标去查，不重复保存。
struct Waiting {
  int patient;      // 患者下标（姓名从这里查）
  int doctor;       // 接诊医生下标（对应诊室从这里查）
  int queueNo;      // 排队号，从 1 开始，同一医生内递增
  int calledCount;  // 已叫号次数：0 未叫，1 已叫，≥2 说明过号了
};

// 预约记录只追加、不删除。保留变更时的医生，连续换班也能还原当时的通知。
// 新旧下标相同代表换班。-1 是旧版停诊取消，-2 表示等待患者选择。
struct BookingNotice {
  static constexpr int awaitingChoice = -2;
  unsigned seq;
  int oldIndex, newIndex;
  int fromDoctor, toDoctor;
  bool wasWaiting;
};

struct VisitState {
  bool checkedIn[kMaxBook]{};  // 同一患者可在不同日期预约同一医生，按凭证关联签到
  RingQueue<BookingNotice, kMaxBook> notices;
  unsigned serial = 0;
  unsigned readThrough[kMaxPatient]{};
};

// 每个日期只保存手工变更。日常运行可复用过去的槽，演示跳日保留已有变更。
struct DailyChange {
  int quota = 0;  // 0 表示沿用星期模板
  int version = 0;
  bool stopped = false;
};

struct CalendarDay {
  int day = 0;
  DailyChange changes[kMaxDoctor][ClinicCalendar::kSlots]{};
};

struct DatedVisits {
  CalendarDay days[ClinicCalendar::kDays]{};
  int bookingVersion[kMaxBook]{};
  int queueNo[kMaxBook]{};
};

// ================================ 数据总库 ================================
// 全部数据表集中在一个对象里，各功能模块共享同一份数据，不会出现状态不一致。
//
// 总库持有定长表和索引，放在静态存储区或共享映射中。
class Hospital {
 public:
  SeqList<Department, kMaxDept> depts;
  SeqList<Doctor, kMaxDoctor> doctors;
  SeqList<Patient, kMaxPatient> patients;
  SeqList<Booking, kMaxBook> bookings;
  SeqList<Room, kMaxRoom> rooms;

  // 症状与科室的加权二部图：一侧是症状顶点，一侧是科室顶点，边权是关联强度
  BipartiteGraph symptomGraph;

  // 候诊队列：用环形队列实现，先进先出，出队的位置可以被后来的患者循环使用。
  // 全院共用一条队列，靠 doctor 字段区分是哪个诊室的队伍。
  // 不采用「每位医生一条队列」是因为医生有 64 位、每位队列要 32 个位置，
  // 那样光队列就要占 32 KB 以上；共用一条队列既省空间，又能直接按
  // 就诊顺序查看全院候诊情况。
  RingQueue<Waiting, kMaxWaiting> waiting;
  int queueSeq = 0;  // 排队号自增序号

  WeightedGraph road;  // 就诊路网（邻接矩阵 + Floyd 预计算的最短路）

  // 索引：编号 -> 表内下标
  HashMap deptIndex;
  HashMap doctorIndex;
  HashMap patientIndex;
  HashMap roomIndex;

  int ticketSeq = 0;     // 凭证号自增序号
  int versionClock = 0;  // 版本时钟：任何号源变动都取一个新版本号

  // 只在旧布局末尾追加，shared_db.cpp 能原样保留第 4 版已有的数据。
  VisitState visits;
  DatedVisits datedVisits;

  // 排队号在一位医生当前队列中唯一，关联到恰好一张签到凭证。
  int waitingBooking(const Waiting& w) const {
    for (int i = 0; i < bookings.size(); ++i) {
      const auto& b = bookings[i];
      if (visits.checkedIn[i] && datedVisits.queueNo[i] == w.queueNo &&
          b.patient == w.patient && b.doctor == w.doctor) return i;
    }
    return -1;
  }

  // 取消、停诊、换班都要撤掉对应凭证的排队记录，不能影响同医生的另一次预约。
  // 调用前由业务层加锁。
  bool withdrawCheckIn(int index) {
    if (!visits.checkedIn[index]) return false;
    const auto& b = bookings[index];
    const int number = datedVisits.queueNo[index];
    visits.checkedIn[index] = false;
    datedVisits.queueNo[index] = 0;
    for (int i = 0; i < waiting.size(); ++i) {
      const auto& w = waiting.at(i);
      if (w.queueNo == number && w.patient == b.patient && w.doctor == b.doctor)
        return waiting.removeAt(i);
    }
    return false;
  }

  void recordChange(int oldIndex, int newIndex, int from, int to, bool wasWaiting) {
    BookingNotice change{++visits.serial, oldIndex, newIndex, from, to, wasWaiting};
    if (visits.notices.full()) {
      BookingNotice oldest;
      visits.notices.pop(oldest);
    }
    visits.notices.push(change);
  }

  void clear() {
    visits = VisitState{};
    datedVisits = DatedVisits{};
    depts.clear();
    doctors.clear();
    patients.clear();
    bookings.clear();
    rooms.clear();
    symptomGraph.clear();
    waiting.clear();
    queueSeq = 0;
    road.init(0);
    deptIndex.clear();
    doctorIndex.clear();
    patientIndex.clear();
    roomIndex.clear();
    ticketSeq = 0;
    versionClock = 0;
  }

  // ---------------------------- 按编号查找 ----------------------------
  int findDept(const char* code) const { return lookup(deptIndex, code); }
  int findDoctor(const char* code) const { return lookup(doctorIndex, code); }
  int findPatient(const char* code) const { return lookup(patientIndex, code); }
  int findRoom(const char* code) const { return lookup(roomIndex, code); }

  // 教学周使用文本排班；真实日期按星期取模板，用日期键覆盖停诊与号源。
  ScheduleSlot scheduleAt(int doctor, int day, int period) const {
    if (doctor < 0 || doctor >= doctors.size() || !ClinicCalendar::validDay(day) ||
        period < 0 || period >= kMaxSlot) return {};
    const auto& base = doctors[doctor].schedule.slot(ClinicCalendar::weekday(day), period);
    if (!ClinicCalendar::dated(day)) return base.assigned ? base : ScheduleSlot{};
    ScheduleSlot result{};
    if (period >= ClinicCalendar::kSlots) return result;
    result.assigned = base.assigned;
    result.quota = base.assigned ? base.quota : 0;
    const int index = calendarIndex(day);
    if (index >= 0) {
      const auto& change = datedVisits.days[index].changes[doctor][period];
      if (change.quota) {
        result.quota = change.quota;
        result.assigned = true;
      }
      result.version = change.version;
      result.stopped = change.stopped;
    }
    for (int i = 0; i < bookings.size(); ++i) {
      const auto& b = bookings[i];
      if (b.doctor != doctor || b.day != day || b.slot != period) continue;
      if (b.status == BOOKED || b.status == FINISHED) ++result.booked;
      if (datedVisits.bookingVersion[i] > result.version) result.version = datedVisits.bookingVersion[i];
    }
    return result;
  }

  bool hasSchedule(int doctor, int day, int period) const {
    return scheduleAt(doctor, day, period).assigned;
  }

  // 仅文本装载和教学周计数使用直接槽引用。
  ScheduleSlot& slot(int doctor, int day, int period) { return doctors[doctor].schedule.slot(day, period); }

  int remaining(int doctor, int day, int period) const {
    const auto s = scheduleAt(doctor, day, period);
    return s.assigned && !s.stopped && s.quota > s.booked ? s.quota - s.booked : 0;
  }

  int calendarIndex(int day) const {
    const int preferred = day % ClinicCalendar::kDays;
    if (datedVisits.days[preferred].day == day) return preferred;
    for (int i = 0; i < ClinicCalendar::kDays; ++i)
      if (datedVisits.days[i].day == day) return i;
    return -1;
  }

  int calendarSlotForEdit(int day) const {
    int index = calendarIndex(day);
    if (index >= 0) return index;
    const int preferred = day % ClinicCalendar::kDays;
    if (!datedVisits.days[preferred].day) return preferred;
    for (int i = 0; i < ClinicCalendar::kDays; ++i)
      if (!datedVisits.days[i].day) return i;
    if (shared::demoClockAvailable()) return -1;
    const int start = ClinicCalendar::today();
    for (int i = 0; i < ClinicCalendar::kDays; ++i)
      if (datedVisits.days[i].day < start || datedVisits.days[i].day >= start + ClinicCalendar::kDays)
        return i;
    return -1;
  }

  bool updateSchedule(int doctor, int day, int period, ScheduleSlot current) {
    if (!ClinicCalendar::dated(day)) {
      current.version = ++versionClock;
      slot(doctor, day, period) = current;
      return true;
    }
    const int index = calendarSlotForEdit(day);
    if (index < 0) return false;
    auto& row = datedVisits.days[index];
    if (row.day != day) {
      row = CalendarDay{};
      row.day = day;
    }
    row.changes[doctor][period] = {current.quota, ++versionClock, current.stopped};
    return true;
  }

  void bookingChanged(int index, int delta = 0) {
    const auto& b = bookings[index];
    const int version = ++versionClock;
    if (ClinicCalendar::dated(b.day)) {
      datedVisits.bookingVersion[index] = version;
    } else if (hasSchedule(b.doctor, b.day, b.slot)) {
      auto& current = slot(b.doctor, b.day, b.slot);
      current.version = version;
      if (current.booked + delta >= 0) current.booked += delta;
    }
  }

  // ---------------------------- 按名称查找科室 ----------------------------
  int findDeptByName(const char* name) const {
    for (int i = 0; i < depts.size(); ++i)
      if (std::strcmp(depts[i].name, name) == 0) return i;
    return -1;
  }

  // 路网顶点号 -> 房间下标（还原路线时用）
  int findRoomByNode(int node) const {
    for (int i = 0; i < rooms.size(); ++i)
      if (rooms[i].node == node) return i;
    return -1;
  }

  bool isClinic(int index) const {
    if (index < 0 || index >= rooms.size()) return false;
    const auto& r = rooms[index];
    return r.dept >= 0 || std::strstr(r.name, "诊室") != nullptr;
  }

  // 某科室的房间（一个科室通常占同一层的若干连续诊室）
  int roomsOfDept(int deptIdx, int* out, int cap) const {
    int n = 0;
    for (int i = 0; i < rooms.size() && n < cap; ++i)
      if (rooms[i].dept == deptIdx) out[n++] = i;
    return n;
  }

 private:
  static int lookup(const HashMap& map, const char* code) {
    int idx = -1;
    return map.get(code, idx) ? idx : -1;
  }
};

// ------------------------------- 内存规模约束 -------------------------------
static_assert(sizeof(Hospital) < 4 * 1024 * 1024, "数据总库规模超出预期，请检查容量配置");

// ------------------------------- 数据总库的唯一实例 -------------------------------
// 总库有 361 KB，虽然没超过默认的 1MB 线程栈，但一个大对象放在栈上不是好习惯
// （将来加表就可能溢出），因此由 db.cpp 提供一个「函数内静态对象」，
// 各模块统一通过 db() 访问同一份数据。
// 这里只做声明，避免每个 .cpp 各建一份而出现数据不一致。
extern Hospital& db();
