# 灵芽思维（LingyaMind）统一构建
# 依据：三人协作开发统一规范§5.3（预设）、§6.6（显式源文件、AUTOMOC/AUTORCC）、§7.1（分层）。
# 分层：lingya_core只含不依赖界面的领域、序列化和纯规则代码，仅链接Qt Core；
#       lingya_appcore为应用支持层（文档、命令历史、AI契约），含QUndoStack故链接Qt Widgets；
#       可执行目标lingya承载窗口与场景。测试只链接对应层，不把窗口代码塞入核心库。
# 说明：QUndoStack/QUndoCommand位于Qt Widgets模块（Qt 6.8官方模块划分）。
cmake_minimum_required(VERSION 3.21)
project(LingyaMind VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

# Qt模块仅启用规范§5.1列出的集合；M5真实联网需要Network
option(LINGYA_VALIDATOR_ONLY "仅构建同步服务的严格工程校验器" OFF)
if(LINGYA_VALIDATOR_ONLY)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui)
else()
    find_package(Qt6 6.8 REQUIRED COMPONENTS Core Widgets Network Svg Sql Test)
endif()
set(ZLIB_USE_STATIC_LIBS ON)
if(MINGW AND NOT DEFINED ZLIB_ROOT AND NOT DEFINED ENV{ZLIB_ROOT})
    # 冻结 MinGW 将 libz.a 放在编译器的目标目录，而非 Qt Kit 中。
    get_filename_component(lingya_compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
    execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -dumpmachine
        OUTPUT_VARIABLE lingya_compiler_target OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(EXISTS "${lingya_compiler_bin}/../${lingya_compiler_target}/include/zlib.h")
        set(ZLIB_ROOT "${lingya_compiler_bin}/../${lingya_compiler_target}")
    endif()
endif()
find_package(ZLIB REQUIRED)

# 核心库：领域、校验器、JSON序列化与文件服务（纯规则，无界面）
add_library(lingya_core STATIC
    src/services/TemplateLibrary.h
    src/services/TemplateLibrary.cpp
    src/services/ImageService.h
    src/services/ImageService.cpp
    src/services/MindMapImport.h
    src/services/MindMapImport.cpp
    src/services/XMindArchive.h
    src/services/XMindArchive.cpp
    src/domain/Domain.h
    src/domain/Limits.h
    src/domain/TitleRules.h
    src/domain/ProjectFactory.h
    src/domain/ProjectFactory.cpp
    src/domain/ProjectValidator.h
    src/domain/ProjectValidator.cpp
    src/services/ProjectJson.h
    src/services/ProjectJson.cpp
    src/services/FileService.h
    src/services/FileService.cpp
    src/services/RecoveryService.h
    src/services/RecoveryService.cpp
    src/services/SettingsService.h
    src/services/SettingsService.cpp
    src/services/SessionService.h
    src/services/SessionService.cpp
    src/services/UserFileService.h
    src/services/UserFileService.cpp
    src/features/CheckService.h
    src/features/CheckService.cpp
    src/features/CheckAssistant.h
    src/features/CheckAssistant.cpp
    src/features/ReviewService.h
    src/features/ReviewService.cpp
    src/features/ReviewSession.h
    src/features/ReviewSession.cpp
    src/features/PresentationController.h
    src/features/PresentationController.cpp
    src/features/SearchService.h
    src/features/SearchService.cpp
    src/layout/TreeLayout.h
    src/layout/TreeLayout.cpp
    src/layout/FlowLayout.h
    src/layout/FlowLayout.cpp
    src/layout/FishboneLayout.h
    src/layout/FishboneLayout.cpp
)
target_include_directories(lingya_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(lingya_core PUBLIC Qt6::Core Qt6::Gui PRIVATE ZLIB::ZLIB)
if(MSVC)
    target_compile_options(lingya_core PUBLIC /utf-8)
endif()

add_executable(lingya_sync_check tools/validate_project.cpp)
target_link_libraries(lingya_sync_check PRIVATE lingya_core)
if(LINGYA_VALIDATOR_ONLY)
    return()
endif()

# 应用支持层：唯一文档、命令历史与AI契约（QUndoStack需要Qt Widgets）
add_library(lingya_appcore STATIC
    src/document/ProjectDocument.h
    src/document/ProjectDocument.cpp
    src/document/Fragment.h
    src/document/Fragment.cpp
    src/commands/CommandService.h
    src/commands/CommandService.cpp
    src/commands/SnapshotCommand.h
    src/commands/SnapshotCommand.cpp
    src/commands/TaskCommands.h
    src/commands/TaskCommands.cpp
    src/commands/SearchReplaceCommands.h
    src/commands/SearchReplaceCommands.cpp
    src/commands/NodeCommands.h
    src/commands/NodeCommands.cpp
    src/commands/FlowCommands.h
    src/commands/FlowCommands.cpp
    src/commands/ImageCommands.h
    src/commands/ImageCommands.cpp
    src/commands/SheetCommands.h
    src/commands/SheetCommands.cpp
    src/commands/AiCommands.h
    src/commands/AiCommands.cpp
    src/commands/ReviewCommands.h
    src/commands/ReviewCommands.cpp
    src/commands/PresentationCommands.h
    src/commands/PresentationCommands.cpp
    src/commands/DraftCommands.h
    src/commands/DraftCommands.cpp
    src/services/OnlineAuthService.h
    src/services/OnlineAuthService.cpp
    src/services/SyncStore.cpp
    src/services/SyncService.h
    src/services/SyncService.cpp
    src/app/OnlineAccountDialog.h
    src/app/OnlineAccountDialog.cpp
    src/services/ExportService.h
    src/services/ExportService.cpp
    src/services/AppearanceService.h
    src/services/AppearanceService.cpp
    src/ai/AiTypes.h
    src/ai/AiMaterial.h
    src/ai/AiMaterial.cpp
    src/ai/IAiProvider.h
    src/ai/FakeAiProvider.h
    src/ai/FakeAiProvider.cpp
    src/ai/AiValidator.h
    src/ai/AiValidator.cpp
    src/ai/SecretStore.h
    src/ai/SecretStore.cpp
    src/ai/AiService.h
    src/ai/AiService.cpp
    src/ai/PromptLibrary.h
    src/ai/PromptLibrary.cpp
    src/ai/DeepSeekClient.h
    src/ai/DeepSeekClient.cpp
    src/ai/AiServiceFactory.h
    src/ai/AiServiceFactory.cpp
    src/charts/TaskTableModel.h
    src/charts/TaskTableModel.cpp
    src/charts/GanttLayout.h
    src/charts/GanttLayout.cpp
    src/charts/GanttView.h
    src/graphics/ActionIcon.cpp
    src/charts/GanttView.cpp
    src/ui/IssuePanel.h
    src/ui/IssuePanel.cpp
    src/ui/AiPanel.h
    src/ui/AiPanel.cpp
    src/ui/SproutCompanion.h
    src/ui/SproutCompanion.cpp
    src/ui/TemplateGallery.h
    src/ui/TemplateGallery.cpp
)
target_link_libraries(lingya_appcore PUBLIC lingya_core Qt6::Core Qt6::Widgets Qt6::Network Qt6::Sql
    PRIVATE Qt6::Svg)
if(WIN32)
    # SecretStore 使用 Windows 凭据管理器（CredWriteW/CredReadW/CredDeleteW）
    target_link_libraries(lingya_appcore PUBLIC Advapi32)
endif()
if(MSVC)
    target_compile_options(lingya_appcore PUBLIC /utf-8)
endif()

# 可执行目标：窗口装配与画布图元
add_executable(lingya
    src/main.cpp
    src/app/MainWindow.h
    src/app/MainWindow.cpp
    src/app/MainWindowChrome.cpp
    src/app/MainWindowHome.cpp
    src/app/MainWindowSync.cpp
    src/app/MainWindowProperties.cpp
    src/app/MainWindowExport.cpp
    src/app/MainWindowPresentation.cpp
    src/app/MainWindowAi.cpp
    src/app/MainWindowPreferences.cpp
    src/app/MainWindowSearch.cpp
    src/ui/HomePage.h
    src/ui/HomePage.cpp
    src/app/MainWindowFlow.cpp
    src/app/MainWindowCanvas.cpp
    src/app/MainWindowImages.cpp
    src/app/MainWindowOffline.cpp
    src/app/RecoveryDialog.h
    src/app/RecoveryDialog.cpp
    src/app/LoginDialog.h
    src/app/LoginDialog.cpp
    src/app/UserFilesDialog.h
    src/app/UserFilesDialog.cpp
    src/ui/ReviewPage.h
    src/ui/ReviewPage.cpp
    src/graphics/NodeItem.h
    src/graphics/NodeItem.cpp
    resources/resources.qrc
)
target_link_libraries(lingya PRIVATE lingya_appcore Qt6::Widgets)
if(MSVC)
    target_compile_options(lingya PRIVATE /utf-8)
endif()
if(WIN32)
    enable_language(RC)
    configure_file(resources/lingya.rc.in ${CMAKE_CURRENT_BINARY_DIR}/lingya.rc @ONLY)
    target_sources(lingya PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/lingya.rc)
    set_target_properties(lingya PROPERTIES WIN32_EXECUTABLE TRUE)
endif()

# 测试：tst_domain与tst_projectjson只依赖核心库；tst_commands依赖应用支持层
add_executable(lingya_project_check tools/check_projects.cpp)
target_link_libraries(lingya_project_check PRIVATE lingya_appcore)
if(MSVC)
    target_compile_options(lingya_project_check PRIVATE /utf-8)
endif()

enable_testing()
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
