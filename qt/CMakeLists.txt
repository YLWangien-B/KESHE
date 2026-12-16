# =============================================================================
#  HospitalQt —— 医院门诊预约与智能导诊系统（Qt 6 图形界面）
#
#  这一份代码编译出三个程序：
#      patient.exe   患者端：导诊、查医生、预约、取消预约、看路线、签到候诊
#      doctor.exe    医生端：本人排班、本诊室签到、叫号、过号、完成
#      admin.exe     管理端：查医生、预约总览、排班与停诊、叫号/过号/完成、看路线
#
#  三端共用界面层，编译时由 qt_role.cpp 选择角色。
#
#  ---------------------------------------------------------------------------
#  设计要点
#
#  1) 业务层与数据结构层完全复用。它们全部是头文件（src/*.h），
#     所以这个工程只需要额外编译 src/db.cpp 与 src/shared_db.cpp ——
#     前者是数据总库的唯一实例，后者是两端共享同一份数据的机制。
#
#  2) Qt 6.8.3 + MSVC 2022 64 位（与命令行版本同一套工具链，不需要第二个编译器）。
#     构建目录由 tools/build_qt.bat 统一管理。
#
#  3) /utf-8：源文件里大量中文字面量（界面文案），必须让 MSVC
#     按 UTF-8 读源文件、并按 UTF-8 生成窄字符串。少这个开关，
#     中文字面量会被按系统代码页（GBK）编码，与数据文件的 UTF-8 对不上。
#
#  4) QT_NO_KEYWORDS：Qt 默认把 slots / signals 定义成宏，而业务层 ds.h 里
#     有个方法就叫 slots()（排班表的时段数），会被展开成 int () 从而语法错误。
#     关掉关键字污染，自己的代码用 Q_SLOTS / Q_SIGNALS / Q_EMIT。
#
#  5) 两个程序的共享区布局必须一致，所以它们用**完全相同**的编译选项，
#     且都来自同一份源码。shared_db.cpp 会用 sizeof(Hospital) 做运行期校验，
#     不一致时会明确报错而不是把内存解释成垃圾数据。
# =============================================================================
cmake_minimum_required(VERSION 3.16)
project(HospitalQt LANGUAGES CXX)

# 部分环境会把中文 MSVC 输出的 UTF-8 前缀按 GBK 读进缓存。
# 修正后 Ninja 才能跟踪头文件，确保两个进程使用相同的数据布局。
if(MSVC AND CMAKE_CL_SHOWINCLUDES_PREFIX MATCHES "^娉ㄦ剰:")
    set(CMAKE_CL_SHOWINCLUDES_PREFIX "注意: 包含文件:  ")
    set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "${CMAKE_CL_SHOWINCLUDES_PREFIX}")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)

# 复用现有的数据结构层 / 数据层 / 业务层
set(REUSE_SRC "${CMAKE_CURRENT_SOURCE_DIR}/../src")

find_package(Qt6 REQUIRED COMPONENTS Widgets)

# ---------------------------------------------------------------------------
#  界面层源码（两个程序共用）
# ---------------------------------------------------------------------------
set(APP_SOURCES
    src/qt_app.cpp
    src/qt_app.h
    src/qt_common.cpp
    src/qt_common.h
    src/qt_state.cpp
    src/qt_state.h
    src/login_dialog.cpp
    src/login_dialog.h
    src/qt_role.h
    src/qt_widgets.cpp
    src/qt_widgets.h
    src/floor_plan.cpp
    src/floor_plan.h
    src/symptom_text.cpp
    src/page_triage.cpp
    src/page_triage.h
    src/page_doctor.cpp
    src/page_doctor.h
    src/page_booking.cpp
    src/page_booking.h
    src/page_manage.cpp
    src/page_manage.h
    src/page_schedule.cpp
    src/page_schedule.h
    src/page_route.cpp
    src/page_route.h
    src/page_queue.cpp
    src/page_queue.h
    src/page_clinician.cpp
    src/page_clinician.h
    src/page_home.cpp
    src/page_home.h
    src/page_registry.cpp
    src/page_registry.h
    src/page_about.cpp
    src/page_about.h
)

# 复用的底层源码
set(REUSE_SOURCES
    "${REUSE_SRC}/db.cpp"
    "${REUSE_SRC}/shared_db.cpp"
)

set(SHARED_INCLUDES
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${REUSE_SRC}"
)

# /utf-8  见文件头第 3 条
# /W4     与命令行版本同一标准
set(SHARED_OPTIONS /utf-8 /W4 /EHsc /D_CRT_SECURE_NO_WARNINGS)

# ---------------------------------------------------------------------------
# 两端的唯一角色差异在 qt_role.cpp。公共页面和 moc 只编译一次。
add_library(hospital_ui STATIC ${APP_SOURCES} ${REUSE_SOURCES})
target_include_directories(hospital_ui PUBLIC ${SHARED_INCLUDES})
target_compile_options(hospital_ui PUBLIC ${SHARED_OPTIONS})
target_compile_definitions(hospital_ui PUBLIC QT_NO_KEYWORDS)
target_link_libraries(hospital_ui PUBLIC Qt6::Widgets)

foreach(role patient doctor admin)
    add_executable(${role} src/main.cpp src/qt_role.cpp)
    target_link_libraries(${role} PRIVATE hospital_ui)
    set_target_properties(${role} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../build")
endforeach()
target_compile_definitions(admin PRIVATE APP_ROLE_ADMIN)
target_compile_definitions(doctor PRIVATE APP_ROLE_DOCTOR)

# 仅按需编译检查程序。测试创建临时数据目录，不访问日常存档。
foreach(role patient doctor admin)
    add_executable(${role}_check EXCLUDE_FROM_ALL ../tools/ui_check.cpp src/qt_role.cpp)
    target_link_libraries(${role}_check PRIVATE hospital_ui)
    set_target_properties(${role}_check PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/../build")
endforeach()
target_compile_definitions(admin_check PRIVATE APP_ROLE_ADMIN)
target_compile_definitions(doctor_check PRIVATE APP_ROLE_DOCTOR)
