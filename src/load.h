/* =============================================================================
 *  load.h  —  数据装载
 *
 *  题目要求「测试数据通过文本文件读入」。装载按下面的顺序进行，顺序不能颠倒，
 *  因为后面的表要用前面的表做外键校验：
 *      symptoms.txt -> depts.txt -> doctors.txt -> layout.txt
 *      schedules.txt / patients.txt 与其它表无关
 *
 *  文件格式：UTF-8 文本，字段用 '|' 分隔，'#' 开头是注释行。
 *  某一行字段不对或外键找不到时，跳过该行并计入错误数，不中断整个装载，
 *  这样数据文件有小毛病时程序仍能起来，便于排查。
 * ========================================================================== */
#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "model.h"

class Loader {
 public:
  // 装载全部数据。dataDir 形如 "data"。返回是否成功。
  static bool loadAll(Hospital& h, const char* dataDir) {
    h.clear();
    db_ = &h;  // 各 load 函数通过它访问总库，省去逐个传参
    dir_ = dataDir;
    errors_ = 0;
    overflows_ = 0;

    if (!loadSymptoms() || !loadDepts() || !loadDoctors() || !loadSchedules() || !loadPatients() || !loadLayout()) {
      return false;
    }
    repairSampleRooms(h);
    for (int i = 0; i < h.doctors.size(); ++i) {
      Doctor& d = h.doctors[i];
      if (d.room >= 0 && !h.isClinic(d.room)) {
        warn("doctors.txt", "公共设施不能作为诊室：", d.code);
        d.room = -1;
      }
    }
    // 科室顶点数已经在 loadDepts 里设定过了，这里绝不能再调一次
    // setDepartmentCount —— 那个函数会清空全部科室的邻接链头，
    // 把刚建好的边全丢掉（表现是「从症状查得到科室，从科室查不到症状」）。

    // 全部房间与边就位后，用 Floyd 算法一次算出任意两点之间的最短路线
    h.road.floyd();
    return true;
  }

  // 早期样例把每层第二个科室的第三名医生分配到 07 楼梯口。
  // 只识别这四组原始编号和备用室，保留用户另行安排的诊室、预约和排班。
  static int repairSampleRooms(Hospital& h) {
    struct Fix { const char *doctor, *dept, *stairs, *clinic, *floor; };
    const Fix known[] = {
        {"D6", "K02", "RA107", "RA108", "门诊楼1层"},
        {"D15", "K05", "RA207", "RA208", "门诊楼2层"},
        {"D24", "K08", "RB107", "RB108", "内科楼1层"},
        {"D33", "K11", "RB207", "RB208", "内科楼2层"}};
    int changes = 0;
    for (const auto& f : known) {
      const int index = h.findDoctor(f.doctor), dept = h.findDept(f.dept);
      const int old = h.findRoom(f.stairs), next = h.findRoom(f.clinic);
      if (index < 0 || dept < 0 || old < 0 || next < 0 || h.doctors[index].dept != dept ||
          h.doctors[index].room != old || !std::strstr(h.rooms[old].name, "楼梯口")) continue;
      auto& room = h.rooms[next];
      if (room.dept == -1 && std::strstr(room.name, "8诊室(备用)")) {
        room.dept = dept;
        std::snprintf(room.name, sizeof(room.name), "%s%s诊室", f.floor, h.depts[dept].name);
      }
      if (room.dept != dept) continue;
      h.doctors[index].room = next;
      ++changes;
    }
    return changes;
  }

  // 用同一份 layout.txt 构建独立路网，只允许在电梯口之间跨楼层。
  // 不改写已做过 Floyd 的共享路网，避免对其他窗口的最短路查询产生影响。
  static bool loadLiftRoad(const Hospital& h, const char* dir, WeightedGraph& road) {
    road.init(h.road.nodeCount());
    if (!readEdges(h, dir, road, true)) return false;
    road.floyd();
    return true;
  }

  static int errorCount() { return errors_; }
  static int overflowCount() { return overflows_; }

 private:
  // 类内静态成员：整个装载过程共用的总库地址、文件句柄、目录与错误计数
  inline static Hospital* db_ = nullptr;
  inline static const char* dir_ = "data";
  inline static std::FILE* fp_ = nullptr;
  inline static int errors_ = 0;
  inline static int overflows_ = 0;

  static Hospital& hospital() { return *db_; }

  // ------------------------------ 容量检查 ------------------------------
  // 全部数据表的容量都是编译期固定的常量。如果数据文件比容量还大，
  // 记录会被丢弃 —— 这种失败必须是响亮的：静默丢掉几条数据，
  // 后面查到「某个医生不见了」，很难定位到是容量的问题。
  //
  // 这类失败单独计一个 overflows_，与「某几行数据写错了」区分开：
  // main.cpp 会据此给出「请调大 kMax* 常量」的专门提示。
  static bool ensureRoom(const char* file, const char* what, bool hasRoom) {
    if (hasRoom) return true;
    ++errors_;
    ++overflows_;
    std::printf("[数据] %s：%s 已超出容量上限，后面的记录被丢弃。\n", file, what);
    std::printf("       请调大 src/model.h 里对应的 kMax* 常量后重新编译。\n");
    return false;
  }

  // ------------------------------ 文件与行的读取 ------------------------------
  static bool openFile(const char* name, const char* dir = nullptr) {
    char path[512];
    std::snprintf(path, sizeof(path), "%s/%s", dir ? dir : dir_, name);
    fp_ = std::fopen(path, "rb");
    if (!fp_) std::printf("[错误] 打不开数据文件 %s\n", path);
    return fp_ != nullptr;
  }

  static void closeFile() {
    if (fp_) std::fclose(fp_);
    fp_ = nullptr;
  }

  // 记录一行数据的问题，便于定位是哪个文件的哪一行出了问题
  static void warn(const char* file, const char* what, const char* detail = "") {
    ++errors_;
    std::printf("[数据] %s：%s %s\n", file, what, detail);
  }

  // 读取下一个有效行（跳过空行与注释行），去掉行尾换行与行首空白
  static bool nextLine(char* buf, int cap) {
    while (std::fgets(buf, cap, fp_)) {
      int n = static_cast<int>(std::strlen(buf));
      while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
      char* s = buf;
      while (*s == ' ' || *s == '\t') ++s;
      if (*s == '\0' || *s == '#') continue;
      if (s != buf) std::memmove(buf, s, std::strlen(s) + 1);
      return true;
    }
    return false;
  }

  // 按 '|' 切分一行，最多切出 maxFields 个字段；返回实际字段数。
  // 字段缓冲的宽度 Width 由调用方给出：多数表用 64 就够，
  // 科室表里那句描述比较长，用 160。
  template <int Width>
  static int split(char* line, char fields[][Width], int maxFields) {
    int n = 0;
    char* p = line;
    while (n < maxFields) {
      char* bar = std::strchr(p, '|');
      if (bar) *bar = '\0';
      std::snprintf(fields[n], Width, "%s", p);
      ++n;
      if (!bar) break;
      p = bar + 1;
    }
    return n;
  }

  static int nonNegative(const char* s, int max) {
    if (!*s) return -1;
    int value = 0;
    for (; *s; ++s) {
      if (*s < '0' || *s > '9') return -1;
      value = value * 10 + (*s - '0');
      if (value > max) return -1;
    }
    return value;
  }

  // 从一个逗号分隔的整数串里取下 n 个整数
  static int parseInts(const char* s, int* out, int cap) {
    int n = 0;
    const char* p = s;
    while (*p && n < cap) {
      out[n++] = std::atoi(p);
      while (*p && *p != ',') ++p;
      if (*p == ',') ++p;
    }
    return n;
  }

  // 去掉字符串两端的空格（数据文件里常写成「症状名: 权重」）
  static char* trimSpace(char* s) {
    while (*s == ' ' || *s == '\t') ++s;
    int n = static_cast<int>(std::strlen(s));
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = '\0';
    return s;
  }

  // ------------------------------ 症状顶点 ------------------------------
  // 症状表就是二部图里症状侧的顶点表，因此直接往图里加顶点。
  // 行格式：症状名
  //
  // 容量检查交给 addSymptom 自己判：它返回 -1 就说明症状顶点数已经到上限，
  // 多出来的一行必须计入「容量不足」，而不是笼统地记成「数据写错了」。
  static bool loadSymptoms() {
    Hospital& h = hospital();
    if (!openFile("symptoms.txt")) return false;
    char line[256];
    while (nextLine(line, sizeof(line))) {
      if (std::strlen(trimSpace(line)) >= kMaxSymptomName) {
        warn("symptoms.txt", "症状名称过长：", line);
        continue;
      }
      if (h.symptomGraph.addSymptom(trimSpace(line)) < 0) {
        ++errors_;
        ++overflows_;
        std::printf("[数据] symptoms.txt：症状表 已超出容量上限（%d 个），后面的记录被丢弃。\n",
                    BipartiteGraph::kMaxSymptoms);
        std::printf("       请调大 src/ds.h 里 BipartiteGraph::kMaxSymptoms 后重新编译。\n");
        break;
      }
    }
    closeFile();
    return true;
  }

  // ------------------------------ 科室顶点与二部图的边 ------------------------------
  // 行格式：编号|名称|位置|科室描述|关联症状(症状名:权重, 逗号分隔)
  //
  // 科室既是「科室表」里的一条记录，也是二部图科室侧的顶点：科室下标就是顶点号。
  // 关联症状那一列就是二部图的边表，权重的含义是关联强度（1..5）。
  //
  // 注意：科室顶点数在第一行科室处一次性告诉二部图（见下面的 dept == 0）。
  //       不能在循环里每读一行都调一次 setDepartmentCount —— 那个函数会把
  //       所有科室的邻接链头清空，等于把刚建好的边全丢掉；
  //       而且此时已建的边里会引用还没登记为顶点的科室号，addEdge 也会拒绝。
  static bool loadDepts() {
    Hospital& h = hospital();
    if (!openFile("depts.txt")) return false;
    char line[1024];
    while (nextLine(line, sizeof(line))) {
      if (!ensureRoom("depts.txt", "科室表", !h.depts.full())) break;
      char fields[5][160];
      if (split(line, fields, 5) < 5) {
        warn("depts.txt", "字段不足：", line);
        continue;
      }

      Department d;
      std::memset(&d, 0, sizeof(d));  // 见下方说明
      std::snprintf(d.code, sizeof(d.code), "%s", fields[0]);
      std::snprintf(d.name, sizeof(d.name), "%s", fields[1]);
      std::snprintf(d.location, sizeof(d.location), "%s", fields[2]);
      std::snprintf(d.description, sizeof(d.description), "%s", fields[3]);

      const int dept = h.depts.push(d);
      if (dept < 0) break;
      h.deptIndex.put(h.depts[dept].code, dept);

      // 二部图科室侧的顶点数取得比实际科室数大一些（留出到容量上限），
      // 只在第一次调用时设定一次 —— 因为 setDepartmentCount 会清空全部科室的
      // 邻接链头，读一行调一次就会把前一行的边全丢掉。
      // 顶点数取上限不影响正确性：它只是「允许出现的科室号范围」，
      // 真正有多少个科室由 h.depts.size() 决定。
      if (dept == 0) h.symptomGraph.setDepartmentCount(kMaxDept);

      // 解析「症状名:权重, 症状名:权重, ...」，每一项给二部图加一条边
      char* item = fields[4];
      while (*item) {
        char* comma = std::strchr(item, ',');
        if (comma) *comma = '\0';
        char* colon = std::strchr(item, ':');
        int weight = 1;
        if (colon) {
          *colon = '\0';
          weight = std::atoi(colon + 1);
        }
        // 去掉两端的空格，数据文件里可能写成「症状名: 权重」
        char* name = trimSpace(item);
        if (*name) {
          const int symptom = h.symptomGraph.findSymptom(name);
          if (symptom < 0) {
            warn("depts.txt", "症状词不在 symptoms.txt 中：", name);
          } else if (!h.symptomGraph.addEdge(symptom, dept, weight)) {
            warn("depts.txt", "二部图的边数已达上限，或权重超出 1~5：", name);
          }
        }
        if (!comma) break;
        item = comma + 1;
      }
    }
    closeFile();
    return true;
  }

  // ------------------------------ 医生表 ------------------------------
  // 行格式：编号|姓名|科室编号|职称|擅长领域|房间编号
  // 注意：这里用 memset 而不是 `Doctor d{}` 清零。
// 原因是 Doctor / Department 这些结构体的成员（SeqList、ScheduleTable 等）
// 有自己的构造函数，`{}` 只会调用这些构造函数，**不会清零其余成员**，
// 于是 ScheduleTable 里未排班的槽位会带上栈上的垃圾值 ——
// 表现为「未排班时段的 booked/quota 是随机数」，数据自检会误报负余号。
// 结构体都是 trivially copyable，所以 memset 是安全且彻底的。
static bool loadDoctors() {
    Hospital& h = hospital();
    if (!openFile("doctors.txt")) return false;
    char line[512];
    while (nextLine(line, sizeof(line))) {
      if (!ensureRoom("doctors.txt", "医生表", !h.doctors.full())) break;
      char fields[7][64];
      if (split(line, fields, 7) != 6 || !*fields[0] || !*fields[1] ||
          std::strlen(fields[0]) >= sizeof(Doctor::code) || std::strlen(fields[1]) >= sizeof(Doctor::name) ||
          std::strlen(fields[3]) >= sizeof(Doctor::title) || std::strlen(fields[4]) >= sizeof(Doctor::skill) ||
          std::strlen(fields[5]) >= sizeof(Room::code) || h.findDoctor(fields[0]) >= 0) {
        warn("doctors.txt", "字段非法或编号重复：", line);
        continue;
      }
      Doctor d;
      std::memset(&d, 0, sizeof(d));  // 见下方说明
      std::snprintf(d.code, sizeof(d.code), "%s", fields[0]);
      std::snprintf(d.name, sizeof(d.name), "%s", fields[1]);
      std::snprintf(d.title, sizeof(d.title), "%s", fields[3]);
      std::snprintf(d.skill, sizeof(d.skill), "%s", fields[4]);
      d.dept = h.findDept(fields[2]);  // 外键：科室编号
      d.room = -1;                     // 房间号要等 layout 装载完才能查，先记下编号
      d.rankSum = 0;
      d.rankCount = 0;
      if (d.dept < 0) {
        warn("doctors.txt", "科室编号不存在：", fields[2]);
        continue;
      }
      // 房间编号暂存在 pendingRoom_ 里，与医生下标一一对应
      const int idx = h.doctors.push(d);
      if (idx < 0) break;
      std::snprintf(pendingRoom_[idx], sizeof(pendingRoom_[0]), "%s", fields[5]);
      h.doctorIndex.put(h.doctors[idx].code, idx);
    }
    closeFile();
    return true;
  }

  // ------------------------------ 排班表 ------------------------------
  // 行格式：医生编号|日期(0..6)|时段(0上午 1下午)|最大接诊数
  // 排班是「每位医生一张 日期×时段 二维数组」，装载时按两个下标直接填格子。
  static bool loadSchedules() {
    Hospital& h = hospital();
    if (!openFile("schedules.txt")) return false;
    char line[256];
    while (nextLine(line, sizeof(line))) {
      char fields[5][64];
      if (split(line, fields, 5) != 4) {
        warn("schedules.txt", "字段不足：", line);
        continue;
      }
      const int doctor = h.findDoctor(fields[0]);
      const int day = nonNegative(fields[1], kMaxDay - 1);
      const int slot = nonNegative(fields[2], 1);
      const int quota = nonNegative(fields[3], kMaxBook);
      if (doctor < 0 || !ScheduleTable<kMaxDay, kMaxSlot>::validDay(day) ||
          !ScheduleTable<kMaxDay, kMaxSlot>::validSlot(slot)) {
        warn("schedules.txt", "医生或日期时段非法：", line);
        continue;
      }
      if (quota <= 0) {
        warn("schedules.txt", "最大接诊数必须为正整数且不超过预约容量：", line);
        continue;
      }
      if (h.hasSchedule(doctor, day, slot)) {
        warn("schedules.txt", "同一医生同一时段重复排班：", line);
        continue;
      }
      ScheduleSlot& sc = h.slot(doctor, day, slot);
      sc.quota = quota;
      sc.booked = 0;
      sc.version = ++h.versionClock;
      sc.assigned = true;
      sc.stopped = false;
    }
    closeFile();
    return true;
  }

  // ------------------------------ 患者表 ------------------------------
  static bool loadPatients() {
    Hospital& h = hospital();
    if (!openFile("patients.txt")) return false;
    char line[256];
    while (nextLine(line, sizeof(line))) {
      if (!ensureRoom("patients.txt", "患者表", !h.patients.full())) break;
      char fields[4][64];
      if (split(line, fields, 4) != 3 || !*fields[0] || !*fields[1] ||
          std::strlen(fields[0]) >= sizeof(Patient::code) || std::strlen(fields[1]) >= sizeof(Patient::name) ||
          std::strlen(fields[2]) >= sizeof(Patient::phone) || h.findPatient(fields[0]) >= 0) {
        warn("patients.txt", "字段非法或编号重复：", line);
        continue;
      }
      Patient p;
      std::memset(&p, 0, sizeof(p));
      std::snprintf(p.code, sizeof(p.code), "%s", fields[0]);
      std::snprintf(p.name, sizeof(p.name), "%s", fields[1]);
      std::snprintf(p.phone, sizeof(p.phone), "%s", fields[2]);
      const int idx = h.patients.push(p);
      if (idx < 0) break;
      h.patientIndex.put(h.patients[idx].code, idx);
    }
    closeFile();
    return true;
  }

  // --------------------------- 房间与就诊路网 ---------------------------
  // 行格式：房间号|名称|楼层|科室编号(-为公共设施)|路网节点号|相连节点:距离(逗号分隔)
  // 例如：RA101|门诊楼1层心血管内科诊室|0|K01|1|0:10,2:10
  //
  // 要读两遍，顺序不能颠倒：
  //   第一遍读入全部房间，才能知道路网一共有多少个节点；
  //   第二遍才能按「相连节点」建边——节点总数没定下来之前，边无处可放。
  static bool loadLayout() {
    Hospital& h = hospital();

    // ---- 第一遍：房间 ----
    if (!openFile("layout.txt")) return false;
    int maxNode = 0;
    char line[1024];
    while (nextLine(line, sizeof(line))) {
      if (!ensureRoom("layout.txt", "房间表", !h.rooms.full())) break;
      char fields[6][64];
      if (split(line, fields, 6) < 6) {
        warn("layout.txt", "字段不足：", line);
        continue;
      }
      Room r;
      std::memset(&r, 0, sizeof(r));
      std::snprintf(r.code, sizeof(r.code), "%s", fields[0]);
      std::snprintf(r.name, sizeof(r.name), "%s", fields[1]);
      r.floor = nonNegative(fields[2], kMaxFloor - 1);
      // 科室字段：'-' 表示公共设施（电梯口、楼梯口），是合法的；
      // 写了别的编号却查不到，说明数据错了，不能当成「无科室」混过去 ——
      // 否则这个房间就查不出属于哪个科室，导诊推荐出科室后也找不到它的房间。
      if (fields[3][0] == '-') {
        r.dept = -1;
      } else {
        r.dept = h.findDept(fields[3]);
        if (r.dept < 0) {
          warn("layout.txt", "科室编号不存在：", fields[3]);
          continue;
        }
      }
      r.node = nonNegative(fields[4], WeightedGraph::kMaxNodes - 1);
      // 节点号会直接用来索引邻接矩阵，必须是非负且在上限内的。
      // 这里挡一道：否则一个负数会让 maxNode 算错，路网被整体清空，
      // 表现为「所有路线都查不到」，很难想到是数据里一个负号引起的。
      if (!*r.code || r.node < 0 || r.floor < 0 || h.findRoom(r.code) >= 0 || h.findRoomByNode(r.node) >= 0) {
        warn("layout.txt", "节点号或楼层非法：", line);
        continue;
      }
      if (r.node + 1 > maxNode) maxNode = r.node + 1;
      const int idx = h.rooms.push(r);
      if (idx < 0) break;
      h.roomIndex.put(h.rooms[idx].code, idx);
    }
    closeFile();

    // 节点总数确定后初始化路网（内部把全部距离置为不可达）
    h.road.init(maxNode);

    if (!readEdges(h, dir_, h.road, false)) return false;

    // ---- 把医生与房间挂起来：医生表里存的是房间编号，现在才能翻译成下标 ----
    for (int i = 0; i < h.doctors.size(); ++i) {
      const int room = h.findRoom(pendingRoom_[i]);
      h.doctors[i].room = room;
      if (room < 0 && pendingRoom_[i][0]) warn("doctors.txt", "房间编号在 layout.txt 中不存在：", pendingRoom_[i]);
    }
    return true;
  }

  static bool readEdges(const Hospital& h, const char* dir, WeightedGraph& road, bool liftsOnly) {
    if (!openFile("layout.txt", dir)) return false;
    char line[1024];
    bool ok = true;
    bool seen[kMaxRoom]{};
    while (nextLine(line, sizeof(line))) {
      char fields[6][64];
      if (split(line, fields, 6) != 6) { ok = false; continue; }
      const int u = nonNegative(fields[4], WeightedGraph::kMaxNodes - 1);
      const int a = u < 0 ? -1 : h.findRoomByNode(u);
      if (a < 0 || seen[a] || std::strcmp(h.rooms[a].code, fields[0]) ||
          h.rooms[a].floor != nonNegative(fields[2], kMaxFloor - 1)) { ok = false; continue; }
      seen[a] = true;
      char* item = fields[5];
      while (*item) {
        char* comma = std::strchr(item, ',');
        if (comma) *comma = '\0';
        char* colon = std::strchr(item, ':');
        if (colon) *colon = '\0';
        const int weight = colon ? nonNegative(colon + 1, WeightedGraph::kInf - 1) : 10;
        const int v = nonNegative(item, WeightedGraph::kMaxNodes - 1);
        const int b = v < 0 ? -1 : h.findRoomByNode(v);
        if (b < 0 || weight < 0) {
          ok = false;
        } else if (!liftsOnly || h.rooms[a].floor == h.rooms[b].floor ||
                   (std::strstr(h.rooms[a].name, "电梯") && std::strstr(h.rooms[b].name, "电梯"))) {
          if (!road.addEdge(u, v, weight)) ok = false;
        }
        if (!comma) break;
        item = comma + 1;
      }
    }
    if (std::ferror(fp_)) ok = false;
    closeFile();
    for (int i = 0; i < h.rooms.size(); ++i) if (!seen[i]) ok = false;
    if (!ok && !liftsOnly) warn("layout.txt", "请核对节点、楼层、距离和相邻房间");
    return ok || !liftsOnly;
  }

  // 医生表里暂存的房间编号（与医生下标一一对应），layout 装载完再翻译
  inline static char pendingRoom_[kMaxDoctor][10];
};
