# ── Kiriflux Core Library ──────────────────────────────────────────

set(kiriflux_core_SRCS
    AppController.cpp
    CredentialStore.cpp
    DatabaseManager.cpp
    DatabaseManager_Articles.cpp
    DatabaseManager_Sync.cpp
    MinifluxClient.cpp
    OutboxPusher.cpp
    SyncEngine.cpp
    ArticleListModel.cpp
    SidebarModel.cpp
    HtmlDocumentParser.cpp
    ReaderBridge.cpp
    KirifluxLogging.cpp
    NetworkManager.cpp
)

# KConfigXT setup
kconfig_add_kcfg_files(kiriflux_core_SRCS kiriflux.kcfgc GENERATE_MOC)

add_library(kiriflux_core STATIC ${kiriflux_core_SRCS})

target_link_libraries(kiriflux_core PUBLIC
    Qt6::Core
    Qt6::Network
    Qt6::Sql
    Qt6::Qml
    KF6::ConfigCore
    KF6::ConfigGui
    KF6::CoreAddons
    KF6::I18n
    KF6::SyntaxHighlighting
    Qt6Keychain::Qt6Keychain
    ${LEXBOR_LIBRARY}
)

target_include_directories(kiriflux_core PUBLIC ${CMAKE_CURRENT_BINARY_DIR} ${CMAKE_CURRENT_SOURCE_DIR})
target_include_directories(kiriflux_core PRIVATE ${LEXBOR_INCLUDE_DIR})
qt_extract_metatypes(kiriflux_core)
