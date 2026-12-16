/* =============================================================================
 *  shared_db.cpp  —  共享数据区的实现（Win32 内存映射 + 命名互斥体）
 *
 *  这里只用一个平台 API：Win32。它是操作系统自带的接口，性质与 <cstdio> 的
 *  fopen 相同，不属于「数据结构类库」，课程约束不涉及它。
 *  数据结构层（ds.h）、业务层（service*.h）一行都没改。
 * ========================================================================== */
#include "shared_db.h"

#include <cstddef>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <new>  // placement new

#include <windows.h>

#include "load.h"

namespace shared {

namespace {

// 共享内核对象的名字。Local\ 前缀表示「同一个登录会话内可见」，
// 比 Global\ 更安全（后者跨会话，且某些情况下需要额外权限）。
// 按实际文件共享映射，不同数据目录不能共用同一个内核映射名。
constexpr wchar_t kMutexName[] = L"Local\\HospitalSharedMutex";

// 本进程自己的心跳槽下标（-1 = 没加入）
int g_myPeer = -1;

HANDLE g_file = INVALID_HANDLE_VALUE;
HANDLE g_map = nullptr;
HANDLE g_mutex = nullptr;
Block* g_block = nullptr;

// 单进程模式下的数据总库（与拆分之前的 db.cpp 行为一致）
Hospital& localInstance() {
  static Hospital instance;
  return instance;
}

// 把布局信息写进文件头
void fillHeader(Block* b) {
  b->header.magic = kMagic;
  b->header.layoutVersion = kLayoutVersion;
  b->header.sizeofHospital = static_cast<uint32_t>(sizeof(Hospital));
  b->header.initialized = 1;
  b->header.generation = 0;
  b->header.opSeq = 0;
}

// 这个共享区里的数据还能不能用？
// 三种情况下都当作「不能用，要重新装载」：
//   1) 魔数不对         —— 不是一个有效的共享区（或者是别的程序留下的文件）
//   2) 布局版本不同     —— 数据模型改过
//   3) sizeof 不同      —— 两端用了不同的编译器/编译选项，布局对不上，最危险
bool headerUsable(const Block* b) {
  return b->header.magic == kMagic && b->header.layoutVersion == kLayoutVersion &&
         b->header.sizeofHospital == static_cast<uint32_t>(sizeof(Hospital)) &&
         b->header.initialized == 1;
}

// 把共享区初始化成「刚构造完、还没装数据」的状态
void resetBlock(Block* b) {
  std::memset(b, 0, sizeof(Block));
  // Hospital 有默认成员初始值（queueSeq = 0 这类），不是 trivially default
  // constructible，所以不能只用 memset —— 用 placement new 跑一遍构造函数。
  // 对象本身在共享内存里，不占栈。
  new (&b->hospital) Hospital;
}

}  // namespace

// =============================================================================
//  打开 / 关闭
// =============================================================================
bool open(const char* dataDir) {
  if (g_block) return true;  // 已经打开了

  if (!dataDir || !*dataDir || std::strlen(dataDir) + sizeof("/state.bin") > MAX_PATH) return false;
  // ---- 命名互斥体：先建出来，后面的初始化要串行化 ----
  g_mutex = CreateMutexW(nullptr, FALSE, kMutexName);
  if (g_mutex == nullptr) {
    std::printf("[共享] 创建互斥体失败（错误码 %lu）\n", GetLastError());
    return false;
  }

  // 初始化期间的互斥：两个进程同时首次启动时，只让一个去装载数据
  {
    const DWORD wait = WaitForSingleObject(g_mutex, 10000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
      std::printf("[共享] 等待初始化锁超时\n");
      CloseHandle(g_mutex);
      g_mutex = nullptr;
      return false;
    }
  }

  // ---- 打开/创建承载共享内存的文件 ----
  char path[MAX_PATH];
  std::snprintf(path, sizeof(path), "%s/state.bin", dataDir);

  // 用 ANSI 版本：dataDir 本身就是系统代码页的字节（与 load.h 里的 fopen 一致），
  // 中文路径不会出问题。
  g_file = CreateFileA(path, GENERIC_READ | GENERIC_WRITE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE,  // 必须允许别人也打开
                       nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (g_file == INVALID_HANDLE_VALUE) {
    std::printf("[共享] 打不开共享数据文件：%s（错误码 %lu）\n", path, GetLastError());
    ReleaseMutex(g_mutex);
    CloseHandle(g_mutex);
    g_mutex = nullptr;
    return false;
  }

  // 第 4 版的 Hospital 后面紧跟审计和心跳。扩展文件前校验原始布局，
  // 遇到不认识的文件直接退出共享模式，不能截断或重新初始化用户数据。
  constexpr size_t oldHospital = offsetof(Hospital, visits);
  constexpr size_t oldTail = sizeof(Header) + oldHospital;
  constexpr size_t oldSize = oldTail + sizeof(Block::ops) + sizeof(Block::peers);
  LARGE_INTEGER want{}, have{};
  want.QuadPart = sizeof(Block);
  bool upgrade = false;
  auto abandon = []() {
    CloseHandle(g_file);
    g_file = INVALID_HANDLE_VALUE;
    ReleaseMutex(g_mutex);
    CloseHandle(g_mutex);
    g_mutex = nullptr;
    return false;
  };
  if (!GetFileSizeEx(g_file, &have)) return abandon();
  if (have.QuadPart != 0) {
    Header saved{};
    DWORD bytes = 0;
    if (!ReadFile(g_file, &saved, sizeof(saved), &bytes, nullptr) || bytes != sizeof(saved))
      return abandon();
    upgrade = saved.magic == kMagic && saved.initialized == 1 && saved.layoutVersion == 4 &&
              saved.sizeofHospital == oldHospital && have.QuadPart == oldSize;
    if (!upgrade && (have.QuadPart != want.QuadPart || saved.magic != kMagic ||
                     saved.layoutVersion != kLayoutVersion || saved.sizeofHospital != sizeof(Hospital) ||
                     saved.initialized != 1)) {
      std::printf("[共享] 现有文件布局不兼容，已保留原文件。\n");
      return abandon();
    }
  }
  if (have.QuadPart != want.QuadPart &&
      (!SetFilePointerEx(g_file, want, nullptr, FILE_BEGIN) || !SetEndOfFile(g_file))) {
    std::printf("[共享] 扩展共享数据文件失败（错误码 %lu）\n", GetLastError());
    return abandon();
  }

  // ---- 映射 ----
  g_map = CreateFileMappingW(g_file, nullptr, PAGE_READWRITE,
                             static_cast<DWORD>(want.QuadPart >> 32),
                             static_cast<DWORD>(want.QuadPart & 0xFFFFFFFFu), nullptr);
  if (g_map == nullptr) {
    std::printf("[共享] 创建文件映射失败（错误码 %lu）\n", GetLastError());
    return abandon();
  }

  void* view = MapViewOfFile(g_map, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(Block));
  if (view == nullptr) {
    std::printf("[共享] 映射视图失败（错误码 %lu）\n", GetLastError());
    CloseHandle(g_map);
    g_map = nullptr;
    return abandon();
  }

  g_block = static_cast<Block*>(view);

  if (upgrade) {
    auto* raw = static_cast<unsigned char*>(view);
    std::memmove(raw + offsetof(Block, ops), raw + oldTail, oldSize - oldTail);
    Hospital& h = g_block->hospital;
    new (&h.visits) VisitState{};
    // 旧版只有患者和医生。沿用旧版完成就诊时「第一张有效预约」的规则。
    for (int i = 0; i < h.waiting.size(); ++i) {
      const Waiting& w = h.waiting.at(i);
      for (int j = 0; j < h.bookings.size(); ++j) {
        const Booking& b = h.bookings[j];
        if (b.status == BOOKED && b.patient == w.patient && b.doctor == w.doctor) {
          h.visits.checkedIn[j] = true;
          break;
        }
      }
    }
    g_block->header.sizeofHospital = sizeof(Hospital);
    g_block->header.layoutVersion = kLayoutVersion;
    std::printf("[共享] 已保留旧版预约、候诊与审计记录。\n");
  }

  // ---- 判断要不要初始化 ----
  if (headerUsable(g_block)) {
    const int fixed = Loader::repairSampleRooms(g_block->hospital);
    if (fixed) {
      logOp(OP_REPAIR, -1, -1, fixed);
      bump();
      std::printf("[共享] 已纠正 %d 个旧样例诊室分配。\n", fixed);
    }
    std::printf("[共享] 复用已有的共享数据（写操作计数 %u）\n", g_block->header.generation);
  } else {
    std::printf("[共享] 首次初始化共享数据区：%s\n", path);
    resetBlock(g_block);
    if (!Loader::loadAll(g_block->hospital, dataDir) || Loader::errorCount() || Loader::overflowCount()) {
      std::printf("[共享] 装载数据失败，放弃共享模式\n");
      UnmapViewOfFile(g_block);
      g_block = nullptr;
      CloseHandle(g_map);
      g_map = nullptr;
      // 装载失败时恢复新文件为空，修好文本后可以重新初始化。
      LARGE_INTEGER zero{};
      if (SetFilePointerEx(g_file, zero, nullptr, FILE_BEGIN)) SetEndOfFile(g_file);
      return abandon();
    }
    fillHeader(g_block);
    std::printf("[共享] 初始化完成（共享区 %d 字节，其中数据总库 %d 字节）\n",
                static_cast<int>(sizeof(Block)), static_cast<int>(sizeof(Hospital)));
  }

  ReleaseMutex(g_mutex);
  return true;
}

void close() {
  leave();
  if (g_block) {
    UnmapViewOfFile(g_block);
    g_block = nullptr;
  }
  if (g_map) {
    CloseHandle(g_map);
    g_map = nullptr;
  }
  if (g_file != INVALID_HANDLE_VALUE) {
    CloseHandle(g_file);
    g_file = INVALID_HANDLE_VALUE;
  }
  if (g_mutex) {
    CloseHandle(g_mutex);
    g_mutex = nullptr;
  }
}

bool isOpen() { return g_block != nullptr; }

// =============================================================================
//  数据访问
// =============================================================================
Hospital& hospital() {
  if (g_block) return g_block->hospital;
  return localInstance();
}

uint32_t generation() { return g_block ? g_block->header.generation : 0u; }

void bump() {
  if (g_block) ++g_block->header.generation;
}

void logOp(int op, int patient, int doctor, int result) {
  if (!g_block) return;
  // 环形覆盖：seq 从 1 开始，取模定位槽位。最老的记录被新记录盖掉。
  //
  // 序号取自共享区头部（header.opSeq），**不能**用函数内 static：
  // static 是每个进程各一份，两端都从 1 开始编号，写进同一个环形数组时
  // 会互相覆盖，取出来的顺序也会乱。
  // 因为是持有 Lock 时才调用，所以这里自增不需要原子操作。
  Block* b = g_block;
  const uint32_t seq = ++b->header.opSeq;
  OpEntry& e = b->ops[seq % kOpLogSize];
  e.seq = seq;
  e.time = static_cast<uint32_t>(std::time(nullptr));
  e.op = static_cast<int16_t>(op);
  e.patient = static_cast<int16_t>(patient);
  e.doctor = static_cast<int16_t>(doctor);
  e.result = static_cast<int16_t>(result);
}

// =============================================================================
//  心跳
// =============================================================================
// 登录、等待控制台输入及系统睡眠期间可能没有心跳，不能抢走仍在运行的进程的槽。
static bool running(const PeerSlot& p) {
  if (!p.pid) return false;
  HANDLE proc = OpenProcess(SYNCHRONIZE, FALSE, p.pid);
  if (!proc) return GetLastError() != ERROR_INVALID_PARAMETER;
  const bool alive = WaitForSingleObject(proc, 0) != WAIT_OBJECT_0;
  CloseHandle(proc);
  return alive;
}

bool join(uint32_t role) {
  if (!g_block) return false;
  shared::Lock lock;
  const auto pid = GetCurrentProcessId();
  int freeSlot = -1;
  for (int i = 0; i < kMaxPeers; ++i) {
    const PeerSlot& p = g_block->peers[i];
    if (p.pid == pid) { freeSlot = i; break; }
    if (freeSlot < 0 && !running(p)) freeSlot = i;
  }
  if (freeSlot < 0) {
    std::printf("[共享] 同一数据目录最多同时打开 %d 个进程。\n", kMaxPeers);
    return false;
  }
  g_myPeer = freeSlot;
  PeerSlot& p = g_block->peers[freeSlot];
  p.pid = pid;
  p.role = role;
  p.lastSeen = static_cast<uint32_t>(std::time(nullptr));
  return true;
}

void beat() {
  if (!g_block || g_myPeer < 0) return;
  shared::Lock lock;
  auto& p = g_block->peers[g_myPeer];
  if (p.pid == GetCurrentProcessId()) p.lastSeen = static_cast<uint32_t>(std::time(nullptr));
}

void leave() {
  if (!g_block || g_myPeer < 0) return;
  shared::Lock lock;
  auto& p = g_block->peers[g_myPeer];
  if (p.pid == GetCurrentProcessId()) p = {};
  g_myPeer = -1;
}

const char* roleText(uint32_t role) {
  switch (role) {
    case ROLE_PATIENT: return "患者端";
    case ROLE_ADMIN: return "管理端";
    case ROLE_CONSOLE: return "字符界面";
    case ROLE_DOCTOR: return "医生端";
    default: return "未知";
  }
}

int alivePeers() {
  if (!g_block) return 0;
  shared::Lock lock;
  int n = 0;
  for (int i = 0; i < kMaxPeers; ++i) {
    const PeerSlot& p = g_block->peers[i];
    if (p.pid == 0) continue;
    if (i == g_myPeer) continue;                 // 不数自己
    if (running(p)) ++n;
  }
  return n;
}

bool peerInfo(int index, uint32_t* pid, uint32_t* role) {
  if (!g_block) return false;
  shared::Lock lock;
  int seen = 0;
  for (int i = 0; i < kMaxPeers; ++i) {
    const PeerSlot& p = g_block->peers[i];
    if (p.pid == 0 || i == g_myPeer) continue;
    if (!running(p)) continue;
    if (seen == index) {
      if (pid) *pid = p.pid;
      if (role) *role = p.role;
      return true;
    }
    ++seen;
  }
  return false;
}

bool hasStalePeer() {
  if (!g_block) return false;
  shared::Lock lock;
  for (int i = 0; i < kMaxPeers; ++i) {
    const PeerSlot& p = g_block->peers[i];
    if (p.pid == 0 || i == g_myPeer) continue;
    if (!running(p)) return true;
  }
  return false;
}

const OpEntry* opEntries() { return g_block ? g_block->ops : nullptr; }

int opFillCount() {
  if (!g_block) return 0;
  // opSeq 是「写到第几条」，环形数组最多容纳 kOpLogSize 条
  const uint32_t seq = g_block->header.opSeq;
  return seq < static_cast<uint32_t>(kOpLogSize) ? static_cast<int>(seq) : kOpLogSize;
}

const char* opName(int op) {
  switch (op) {
    case OP_RELOAD: return "重载文本";
    case OP_BOOK: return "预约";
    case OP_CANCEL: return "取消预约";
    case OP_CHECKIN: return "签到排队";
    case OP_CALL: return "叫号";
    case OP_PASS: return "过号";
    case OP_FINISH: return "就诊完成";
    case OP_STOP: return "停诊";
    case OP_STOP_CANCEL: return "停诊取消预约";
    case OP_RATE: return "评价";
    case OP_RESUME: return "恢复出诊";
    case OP_REPAIR: return "一致性修复";
    case OP_RESCHEDULE: return "停诊自动改约";
    case OP_ADD_PATIENT: return "登记患者";
    case OP_ADD_DOCTOR: return "登记医生";
    case OP_SHIFT: return "换班";
    case OP_QUOTA: return "调整排班号源";
    case OP_MOVE: return "患者改约";
    default: return "其他";
  }
}

// =============================================================================
//  跨进程互斥
// =============================================================================
Lock::Lock() {
  if (!g_mutex) return;  // 单进程模式：不需要锁

  // 先等 2 秒；超时只是**提醒**，随后继续无限等。
  //
  // 为什么不直接放弃等：放弃就等于在没有互斥的情况下改数据，那比卡住更糟
  // （会真的写坏数据）。这里要解决的是另一个问题 —— 一端被调试器停住或
  // 被系统挂起时，另一端会静悄悄卡死，用户看到的是"程序没反应"。
  // 打一行提示，至少能知道是在等锁，而不是崩了。
  DWORD r = WaitForSingleObject(g_mutex, 2000);
  if (r == WAIT_TIMEOUT) {
    std::printf("[共享] 正在等待另一进程释放数据锁……（对端可能被挂起或卡住）\n");
    std::fflush(stdout);
    r = WaitForSingleObject(g_mutex, INFINITE);
  }
  // WAIT_ABANDONED 表示上一个持有者崩溃了、系统替它释放了锁。
  // 锁是拿到了，但数据可能停在不一致的状态 —— 当作「拿到锁」处理，
  // 让程序继续（界面刷新一次就能看到当前真实状态）。
  held_ = (r == WAIT_OBJECT_0 || r == WAIT_ABANDONED);
  if (r == WAIT_ABANDONED) {
    std::printf("[共享] 警告：上一个进程异常退出，数据可能不一致\n");
  }
}

Lock::~Lock() {
  if (held_ && g_mutex) ReleaseMutex(g_mutex);
}

}  // namespace shared
