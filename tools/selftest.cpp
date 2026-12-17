// 数据源只读 _test/data，登记写入只使用 build 下新建的独立目录。
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstring>
#include "load.h"
#include "service.h"
#include "service_extra.h"
#include "service_queue.h"

static int checks = 0;
#define CHECK(expr) do { ++checks; if (!(expr)) { \
  std::printf("[FAIL] line %d: %s\n", __LINE__, #expr); return 1; } } while (0)

static int checkStructures() {
  SeqList<int, 2> ids;
  CHECK(ids.empty() && ids.push(10) == 0 && ids.push(20) == 1);
  CHECK(ids.full() && ids.push(30) == -1 && !ids.removeAt(2));
  CHECK(ids.removeAt(0) && ids.size() == 1 && ids[0] == 20);
  RingQueue<int, 3> q;
  int n = -1;
  CHECK(!q.pop(n) && q.push(1) && q.push(2) && q.push(3) && !q.push(4));
  CHECK(q.pop(n) && n == 1 && q.push(4));
  CHECK(q.removeAt(1) && q.at(0) == 2 && q.at(1) == 4 && !q.removeAt(-1));
  HashMap map;
  CHECK(map.put("AB", 1) && map.put("BA", 2) && map.put("AB", 3));
  CHECK(map.size() == 2 && map.get("AB", n) && n == 3 && map.get("BA", n) && n == 2);
  CHECK(!map.put("123456789012345678901234", 4) && !map.get(nullptr, n));
  ScheduleTable<7, 2> week;
  CHECK(!week.assigned(-1, 1) && week.remaining(7, 0) == 0);
  auto& cell = week.slot(1, 0);
  cell = {};
  cell.assigned = true;
  cell.quota = 3;
  cell.booked = 1;
  CHECK(week.remaining(1, 0) == 2 && week.remaining(1, 1) == 0);
  cell.stopped = true;
  CHECK(week.remaining(1, 0) == 0);
  WeightedGraph graph;
  graph.init(4);
  CHECK(graph.addEdge(0, 1, 3) && graph.addEdge(1, 2, 4) && graph.addEdge(0, 2, 9));
  CHECK(!graph.addEdge(-1, 2, 4) && !graph.addEdge(0, 1, -1));
  graph.floyd();
  int path[4];
  CHECK(graph.distance(0, 2) == 7 && !graph.reachable(0, 3));
  CHECK(graph.buildPath(2, 0, path, 4) == 3 && path[1] == 1 && graph.buildPath(0, 2, path, 2) == 0);
  BipartiteGraph bip;
  bip.clear();
  bip.setDepartmentCount(2);
  CHECK(bip.addSymptom("A") == 0 && bip.addSymptom("A") == 0 && bip.addSymptom("B") == 1);
  CHECK(bip.addEdge(0, 1, 2) && bip.addEdge(0, 1, 4) && !bip.addEdge(1, 1, 6));
  CHECK(bip.edgeCount() == 1 && bip.adjacencyCount() == 2);
  CHECK(bip.weightOf(0, 1) == 4 && bip.edgeWeight(bip.firstSymptomOf(1)) == 4);
  struct Record { int score, id; };
  Record ranked[2]{};
  auto better = [](Record a, Record b) { return a.score > b.score; };
  n = 0;
  insertSorted(ranked, n, 0, Record{1, 1}, better);
  CHECK(!n);
  for (int i = 1; i <= 3; ++i) insertSorted(ranked, n, 2, Record{1, i}, better);
  CHECK(n == 2 && ranked[0].id == 1 && ranked[1].id == 2);
  insertSorted(ranked, n, 2, Record{5, 4}, better);
  CHECK(n == 2 && ranked[0].id == 4 && ranked[1].id == 1);
  std::printf("[PASS] %d structure and sorting checks\n", checks);
  return 0;
}

int main() {
  if (checkStructures()) return 1;
  checks = 0;
  Hospital& h = db();
  auto load = [&]() { return Loader::loadAll(h, "_test/data") &&
      !Loader::errorCount() && !Loader::overflowCount(); };
  CHECK(load());
  CHECK(h.doctors.size() == 36 && h.depts.size() == 12 && h.patients.size() == 12);
  CHECK(h.symptomGraph.edgeCount() == 32 && h.symptomGraph.adjacencyCount() == 64 && h.rooms.size() == 48);
  for (int i = 0; i < h.doctors.size(); ++i) {
    const auto& d = h.doctors[i];
    CHECK(h.isClinic(d.room) && h.rooms[d.room].dept == d.dept);
  }
  CHECK(!h.isClinic(h.findRoom("RA100")) && !h.isClinic(h.findRoom("RA107")));
  CHECK(Registry::addDoctor(h, "", "D37", "测试", h.depts[0].name, "主治医师", "", "RA107") == Registry::REG_BAD_ROOM);
  h.doctors[h.findDoctor("D6")].room = h.findRoom("RA107");
  CHECK(Loader::repairSampleRooms(h) == 1 && Loader::repairSampleRooms(h) == 0);
  CHECK(h.doctors[h.findDoctor("D6")].room == h.findRoom("RA108"));
  const int a = h.findPatient("P1"), b = h.findPatient("P2");
  const int x = h.findDoctor("D1"), y = h.findDoctor("D3");
  CHECK(a >= 0 && b >= 0 && x >= 0 && y >= 0);
  const auto route = Route::between(h, h.findRoom("RA101"), h.findRoom("RA209"));
  CHECK(route.found && route.totalDistance == 70 && route.floorChanges == 1);
  CHECK(!Route::between(h, -1, 0).found);
  static WeightedGraph lift;
  CHECK(Loader::loadLiftRoad(h, "_test/data", lift));
  const int lower = h.findRoom("RA107"), upper = h.findRoom("RA207");
  CHECK(Route::between(h, lower, upper).totalDistance == 20);
  const auto accessible = Route::via(h, lift, lower, upper);
  CHECK(accessible.found && accessible.totalDistance == 80 && accessible.cumulative[3] == 80);
  CHECK(Loader::errorCount() == 0 && Route::between(h, lower, upper).totalDistance == 20);
  bool pairsOK = true;
  for (int i = 0; i < h.rooms.size(); ++i) {
    for (int j = 0; j < h.rooms.size(); ++j) {
      const auto path = Route::via(h, lift, i, j);
      const auto direct = Route::between(h, i, j);
      if (!path.found || !direct.found || path.totalDistance < direct.totalDistance ||
          path.cumulative[path.stepCount - 1] != path.totalDistance) pairsOK = false;
      for (int k = 1; k < path.stepCount; ++k) {
        const Room& prev = h.rooms[path.steps[k - 1]];
        const Room& next = h.rooms[path.steps[k]];
        if (prev.floor != next.floor && (!std::strstr(prev.name, "电梯") || !std::strstr(next.name, "电梯")))
          pairsOK = false;
      }
    }
  }
  CHECK(pairsOK);  // 48 × 48 对起终点，逐条检查换层位置和距离

  auto book = [&](int p, int doc, int day) { return BookingOps::create(h, p, doc, day, 0).result; };
  CHECK(book(a, x, -1) == BookingOps::INVALID);
  CHECK(book(a, x, 0) == BookingOps::OK);
  CHECK(book(a, y, 0) == BookingOps::CONFLICT);
  CHECK(book(a, x, 2) == BookingOps::OK);
  CHECK(Queue::checkIn(h, a, x, 1) == QUEUE_OK);
  CHECK(Queue::checkIn(h, a, x, 0) == QUEUE_DUP);
  CHECK(BookingOps::cancel(h, b, "TK0001").result == BookingOps::NOT_FOUND);
  const auto plan = StopClinic::preview(h, x, 0, 0);
  CHECK(plan.clock == h.versionClock && plan.count == 1 && plan.indices[0] == 0);
  CHECK(h.bookings.size() == 2 && !h.slot(x, 0, 0).stopped && !h.visits.serial);
  CHECK(StopClinic::apply(h, x, 0, 0, plan.clock - 1) < 0);
  CHECK(Shift::transfer(h, x, 0, 0, y, h.slot(x, 0, 0).version - 1).result == Shift::SHIFT_CHANGED);
  CHECK(Shift::transfer(h, x, 0, 0, h.findDoctor("D5")).result == Shift::SHIFT_OTHER_DEPT);
  CHECK(h.bookings.size() == 2 && !h.slot(x, 0, 0).stopped && !h.visits.serial);
  CHECK(StopClinic::apply(h, x, 0, 0, plan.clock) == 1);
  CHECK(h.bookings[0].status == STOPPED_PENDING && h.bookings.size() == 2 &&
        h.remaining(y, 0, 0) == 9 && h.visits.notices.at(0).newIndex == BookingNotice::awaitingChoice);
  const auto stopChoices = StopClinic::choices(h, h.bookings[0]);
  CHECK(stopChoices.sameTimeCount == 1 && stopChoices.sameTime[0].doctor == y && stopChoices.sameDoctorCount > 0);
  CHECK(StopClinic::confirm(h, b, 0, stopChoices.sameTime[0]).result == BookingOps::NOT_ACTIVE);
  CHECK(StopClinic::confirm(h, a, 0, {y, 4, 0}).result == BookingOps::INVALID);
  CHECK(StopClinic::confirm(h, a, 0, {x, 2, 0}).result == BookingOps::CONFLICT);
  CHECK(StopClinic::confirm(h, a, 0, {x, 4, 0}).index == 2);
  CHECK(StopClinic::confirm(h, a, 0, stopChoices.sameTime[0]).result == BookingOps::NOT_ACTIVE);
  CHECK(h.bookings[0].status == RESCHEDULED && h.bookings[2].day == 4 &&
        h.visits.notices.at(0).newIndex == 2);
  CHECK(h.visits.checkedIn[1] && h.waiting.size() == 1);
  CHECK(book(b, x, 0) == BookingOps::STOPPED);
  CHECK(StopClinic::resume(h, x, 0, 0));
  CHECK(h.remaining(x, 0, 0) == 15);
  CHECK(!Rating::submit(h, 1, 5));
  int who = -1;
  CHECK(Queue::callNext(h, x, who) == QUEUE_OK && who == a);
  CHECK(Queue::finish(h, a, x) == QUEUE_OK);
  CHECK(h.bookings[1].status == FINISHED && h.bookings[2].status == BOOKED);
  CHECK(Rating::submit(h, 1, 5) && !Rating::submit(h, 1, 4));
  CHECK(Rating::average10(h.doctors[x]) == 50);
  CHECK(Queue::checkIn(h, a, x, 2) == QUEUE_OK);
  CHECK(Shift::transfer(h, x, 4, 0, y).moved == 1);
  CHECK(h.bookings[2].doctor == y && !std::strcmp(h.bookings[2].ticket, "TK0003"));
  CHECK(h.slot(x, 4, 0).stopped && h.remaining(y, 4, 0) == 8);
  CHECK(h.waiting.empty() && !h.visits.checkedIn[2]);
  CHECK(Queue::checkIn(h, a, x, 2) == QUEUE_BAD_TICKET);
  CHECK(h.visits.notices.size() == 2 && h.visits.notices.at(1).wasWaiting);
  BookingOps::acknowledge(h, a, 1);
  CHECK(h.visits.readThrough[a] == 1 && h.visits.readThrough[b] == 0);
  CHECK(Queue::checkIn(h, a, y, 2) == QUEUE_OK);
  CHECK(BookingOps::cancel(h, a, "TK0003").left == 9);
  CHECK(h.waiting.empty() && !h.visits.checkedIn[2]);
  CHECK(BookingOps::cancel(h, a, "TK0003").result == BookingOps::NOT_ACTIVE);
  CHECK(Health::check(h).ok());

  CHECK(load());
  CHECK(book(a, x, 0) == BookingOps::OK);
  h.slot(y, 0, 0).booked = h.slot(y, 0, 0).quota;
  CHECK(Shift::transfer(h, x, 0, 0, y).result == Shift::SHIFT_NO_ROOM);
  CHECK(h.bookings[0].doctor == x && !h.slot(x, 0, 0).stopped && !h.visits.serial);
  CHECK(StopClinic::apply(h, x, 0, 0) == 1);
  for (int d = 0; d < kMaxDay; ++d)
    for (int s = 0; s < 2; ++s)
      if (h.hasSchedule(x, d, s)) h.slot(x, d, s).stopped = true;
  const auto unavailable = StopClinic::choices(h, h.bookings[0]);
  CHECK(unavailable.sameTimeCount == 0 && unavailable.sameDoctorCount == 0);
  CHECK(StopClinic::confirm(h, a, 0, {y, 0, 0}).result == BookingOps::FULL &&
        h.bookings[0].status == STOPPED_PENDING && h.ticketSeq == 1);
  h.slot(y, 0, 0).booked = 0;
  CHECK(StopClinic::confirm(h, a, 0, {y, 0, 0}).index == 1 &&
        h.bookings[1].doctor == y && h.remaining(y, 0, 0) == 8);
  CHECK(load());
  h.slot(x, 0, 0).quota = 1;
  CHECK(book(a, x, 0) == BookingOps::OK && book(b, x, 0) == BookingOps::FULL);
  while (!h.bookings.full()) { Booking dummy{}; dummy.status = CANCELLED; h.bookings.push(dummy); }
  const int version = h.versionClock;
  CHECK(book(b, y, 0) == BookingOps::TABLE_FULL);
  CHECK(h.ticketSeq == 1 && h.versionClock == version && h.remaining(y, 0, 0) == 9);
  CHECK(StopClinic::apply(h, x, 0, 0) == 1 && h.ticketSeq == 1);
  CHECK(StopClinic::confirm(h, a, 0, {y, 0, 0}).result == BookingOps::TABLE_FULL &&
        h.bookings[0].status == STOPPED_PENDING && h.remaining(y, 0, 0) == 9);
  CHECK(load());
  const int dept = h.doctors[x].dept;
  int guard[2] = {-1, 999};
  CHECK(DoctorRank::rank(h, dept, 0, 0, guard, 1) == 1 && guard[1] == 999);
  CHECK(DoctorRank::rankQuality(h, dept, guard, 1) == 1 && guard[1] == 999);
  CHECK(book(a, x, 0) == BookingOps::OK && book(a, x, 2) == BookingOps::OK);
  BookingOps::Choice choices[32];
  const int n = BookingOps::choices(h, a, dept, choices, 32, -1, 0);
  CHECK(n > 0);
  for (int i = 0; i < n; ++i) {
    const auto& c = choices[i];
    CHECK(h.remaining(c.doctor, c.day, c.slot) > 0 &&
          !BookingOps::sameSlotConflict(h, a, c.day, c.slot));
  }
  CHECK(BookingOps::create(h, a, y, 2, 0, 0, x).result == BookingOps::CONFLICT);
  CHECK(h.bookings[0].status == BOOKED && h.bookings.size() == 2);
  CHECK(BookingOps::create(h, b, y, 0, 0, 0, x).result == BookingOps::NOT_ACTIVE);
  CHECK(BookingOps::create(h, a, y, 0, 0, 0, x).index == 2);
  CHECK(h.bookings[0].status == MOVED_BY_PATIENT && h.remaining(x, 0, 0) == 15);
  CHECK(h.remaining(y, 0, 0) == 8 && h.bookings[2].status == BOOKED);
  CHECK(Queue::checkIn(h, a, y, 2) == QUEUE_OK);
  CHECK(BookingOps::create(h, a, x, 0, 0, 2, y).result == BookingOps::NOT_ACTIVE);
  CHECK(Health::check(h).ok());
  int rec[kMaxDept];
  const int nr = Referral::recommend(h, dept, 0, 0, rec, kMaxDept);
  CHECK(nr > 0);
  for (int i = 0; i < nr; ++i)
    CHECK(rec[i] != dept && Referral::similarity(h, dept, rec[i]) > 0 &&
          Referral::freeSlots(h, rec[i], 0, 0) > 0);
  CHECK(load());
  CHECK(!h.hasSchedule(x, 0, 1));
  CHECK(ScheduleOps::setQuota(h, x, 0, 1, 3, -1) == ScheduleOps::SAVED);
  CHECK(h.remaining(x, 0, 1) == 3);
  CHECK(ScheduleOps::setQuota(h, x, 0, 1, 5, -1) == ScheduleOps::CHANGED);
  CHECK(ScheduleOps::setQuota(h, -1, 0, 0, 10, -1) == ScheduleOps::INVALID);
  CHECK(ScheduleOps::setQuota(h, x, 0, 1, 0, -1) == ScheduleOps::INVALID);
  const int whenOpened = h.slot(x, 0, 1).version;
  CHECK(BookingOps::create(h, a, x, 0, 1).result == BookingOps::OK);
  CHECK(BookingOps::create(h, b, x, 0, 1).result == BookingOps::OK);
  CHECK(ScheduleOps::setQuota(h, x, 0, 1, 8, whenOpened) == ScheduleOps::CHANGED);
  CHECK(ScheduleOps::setQuota(h, x, 0, 1, 1, h.slot(x, 0, 1).version) == ScheduleOps::TOO_SMALL);
  CHECK(ScheduleOps::setQuota(h, x, 0, 1, 2, h.slot(x, 0, 1).version) == ScheduleOps::SAVED);
  CHECK(h.remaining(x, 0, 1) == 0);
  CHECK(StopClinic::apply(h, x, 0, 1) == 2 && h.bookings.size() == 2);
  CHECK(StopClinic::confirm(h, a, 0, {x, 0, 0}).index == 2);
  CHECK(StopClinic::confirm(h, b, 1, {x, 0, 0}).index == 3);
  CHECK(h.bookings[2].day == 0 && h.bookings[2].slot == 0);
  CHECK(ScheduleOps::setQuota(h, x, 0, 1, 6, h.slot(x, 0, 1).version) == ScheduleOps::STOPPED);
  CHECK(Health::check(h).ok());
  h.slot(x, 0, 0).booked = 0;
  CHECK(Health::check(h).slotUnder == 1 && Health::repair(h) == 1 && h.slot(x, 0, 0).booked == 2);
  h.slot(x, 0, 0).booked = 16;
  CHECK(!Health::check(h).ok() && Health::check(h).overQuota == 1);
  CHECK(load());
  using namespace Registry;
  CHECK(addPatient(h, "", "P13", "甲", "") == REG_IO);
  CHECK(addPatient(h, "", "P13", "甲|乙", "") == REG_BAD_FIELD);
  CHECK(addPatient(h, "", "#P13", "甲", "") == REG_BAD_FIELD);
  CHECK(addPatient(h, "", "P13", "甲", "1234567890123456") == REG_TOO_LONG);
  CHECK(addPatient(h, "", "P1", "甲", "") == REG_DUP_CODE);
  CHECK(addDoctor(h, "", "D37", "乙", h.depts[0].name, "主治医师", "a\nb", "") == REG_BAD_FIELD);
  CHECK(addDoctor(h, "", "D37", "乙", h.depts[0].name, "主治医师", "", "") == REG_IO);
  CHECK(h.patients.size() == 12 && h.doctors.size() == 36 && h.findPatient("P13") < 0);
  char dir[120], path[192], seed[192];
  std::snprintf(dir, sizeof(dir), "build/test-%lu-%llu", GetCurrentProcessId(), GetTickCount64());
  CHECK(CreateDirectoryA(dir, nullptr));
  const char* files[] = {"patients", "doctors", "schedules", "symptoms", "depts", "layout"};
  for (const char* file : files) {
    std::snprintf(seed, sizeof(seed), "_test/data/%s.txt", file);
    std::snprintf(path, sizeof(path), "%s/%s.txt", dir, file);
    CHECK(CopyFileA(seed, path, TRUE));
  }
  std::snprintf(path, sizeof(path), "%s/patients.txt", dir);
  auto* file = std::fopen(path, "wb");
  CHECK(file != nullptr);
  CHECK(std::fputs("P1|测试|", file) >= 0 && std::fclose(file) == 0);
  CHECK(Loader::loadAll(h, dir) && !Loader::errorCount());
  CHECK(addPatient(h, dir, "P13", "重名", "") == REG_OK);
  CHECK(addPatient(h, dir, "P13", "重名", "") == REG_DUP_CODE);
  CHECK(addDoctor(h, dir, "D37", "乙", h.depts[0].name, "主治医师", "", "") == REG_OK);
  CHECK(Loader::loadAll(h, dir) && !Loader::errorCount());
  CHECK(h.patients.size() == 2 && h.findPatient("P13") == 1 && h.findDoctor("D37") == 36);
  CHECK(h.doctors[36].room == -1 && !h.hasSchedule(36, 0, 0));
  CHECK(appendLineToFile(dir, "schedules.txt", "D37|bad|0|10"));
  CHECK(appendLineToFile(dir, "schedules.txt", "D37|0|0|10junk"));
  CHECK(appendLineToFile(dir, "patients.txt", "P13|重复|"));
  CHECK(Loader::loadAll(h, dir) && Loader::errorCount() == 3);
  CHECK(h.patients.size() == 2 && !h.hasSchedule(36, 0, 0));
  for (const char* name : files) {
    std::snprintf(path, sizeof(path), "%s/%s.txt", dir, name);
    CHECK(DeleteFileA(path));
  }
  CHECK(RemoveDirectoryA(dir));
  std::printf("[PASS] %d checks\n", checks);
  return 0;
}
