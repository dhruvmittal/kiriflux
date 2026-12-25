find_package(Qt6 REQUIRED COMPONENTS Test)

option(KIRIFLUX_ENABLE_LIVE_TESTS "Build live Miniflux server integration tests" OFF)

function(kiriflux_add_test name)
    add_executable(${name} ${name}.cpp)
    target_link_libraries(${name} PRIVATE
        kiriflux_core
        Qt6::Test
        ${ARGN}
    )
    add_test(NAME ${name} COMMAND ${name})
    set(_test_env_dir "${CMAKE_CURRENT_BINARY_DIR}/test-env/${name}")
    set_tests_properties(${name} PROPERTIES
        ENVIRONMENT "HOME=${_test_env_dir};XDG_CONFIG_HOME=${_test_env_dir}/config;XDG_DATA_HOME=${_test_env_dir}/data;XDG_CACHE_HOME=${_test_env_dir}/cache"
    )
endfunction()

kiriflux_add_test(DatabaseManagerTest)
kiriflux_add_test(AppControllerTest)
kiriflux_add_test(ArticleListModelTest)
kiriflux_add_test(FeedListModelTest)
kiriflux_add_test(CategoryListModelTest)
kiriflux_add_test(SidebarModelTest)
if(KIRIFLUX_ENABLE_LIVE_TESTS)
    kiriflux_add_test(SyncTest)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/secrets.h")
        target_compile_definitions(SyncTest PRIVATE EXISTS_SECRETS)
    endif()
endif()
kiriflux_add_test(BatchSyncTest)
kiriflux_add_test(OutboxPusherTest)
kiriflux_add_test(SettingsManagerTest)
kiriflux_add_test(NetworkManagerTest)
kiriflux_add_test(ImagePrefetchTest)
kiriflux_add_test(HtmlDocumentParserTest)

add_executable(ImageProviderTest
    ImageProviderTest.cpp
    ${CMAKE_SOURCE_DIR}/src/KirifluxImageProvider.cpp
)
target_include_directories(ImageProviderTest PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/core
)
target_link_libraries(ImageProviderTest PRIVATE
    kiriflux_core
    Qt6::Test
    Qt6::Quick
    Qt6::Gui
)
add_test(NAME ImageProviderTest COMMAND ImageProviderTest)
set(_image_provider_env_dir "${CMAKE_CURRENT_BINARY_DIR}/test-env/ImageProviderTest")
set_tests_properties(ImageProviderTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${_image_provider_env_dir};XDG_CONFIG_HOME=${_image_provider_env_dir}/config;XDG_DATA_HOME=${_image_provider_env_dir}/data;XDG_CACHE_HOME=${_image_provider_env_dir}/cache"
)

add_executable(QmlReaderTest
    QmlReaderTest.cpp
    ${CMAKE_SOURCE_DIR}/src/KirifluxImageProvider.cpp
)
target_include_directories(QmlReaderTest PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/core
)
target_link_libraries(QmlReaderTest PRIVATE
    kiriflux_core
    Qt6::Test
    Qt6::Quick
    Qt6::Gui
    KF6::I18nQml
)
target_compile_definitions(QmlReaderTest PRIVATE KIRIFLUX_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME QmlReaderTest COMMAND QmlReaderTest)
set(_qml_reader_env_dir "${CMAKE_CURRENT_BINARY_DIR}/test-env/QmlReaderTest")
set_tests_properties(QmlReaderTest PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOME=${_qml_reader_env_dir};XDG_CONFIG_HOME=${_qml_reader_env_dir}/config;XDG_DATA_HOME=${_qml_reader_env_dir}/data;XDG_CACHE_HOME=${_qml_reader_env_dir}/cache"
)
