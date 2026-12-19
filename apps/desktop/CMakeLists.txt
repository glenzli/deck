find_package(Qt6 6.9 REQUIRED COMPONENTS Concurrent Multimedia Quick QuickControls2 Svg LinguistTools)
find_package(Threads REQUIRED)
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/scripts/check_cardkit_source.py"
    OUTPUT_QUIET COMMAND_ERROR_IS_FATAL ANY)
qt_standard_project_setup(REQUIRES 6.9 I18N_TRANSLATED_LANGUAGES zh_CN)
qt_policy(SET QTP0004 NEW)
set(upstream "${DECK_SHAPE_SOURCE}/apps/desktop")
set(bridge_target "${CMAKE_BINARY_DIR}/shape-cargo-target")
set(bridge_include "${CMAKE_BINARY_DIR}/cxxbridge")
set(cargo_target "${CMAKE_BINARY_DIR}/cargo-target")
if(CMAKE_BUILD_TYPE STREQUAL "Release")
    set(profile release)
    set(release_argument --release)
else()
    set(profile debug)
endif()
if(WIN32)
    set(bridge_archive "${bridge_target}/${profile}/shape_desktop_bridge.lib")
    set(cli_binary "${cargo_target}/${profile}/deck-cli.exe")
else()
    set(bridge_archive "${bridge_target}/${profile}/libshape_desktop_bridge.a")
    set(cli_binary "${cargo_target}/${profile}/deck-cli")
endif()
set(cargo_environment "${CMAKE_COMMAND}" -E env CARGO_BUILD_JOBS=2)
if(APPLE)
    list(APPEND cargo_environment MACOSX_DEPLOYMENT_TARGET=26.0)
endif()
file(GLOB_RECURSE local_cardkit_inputs CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/third_party/shape-core/*" "${CMAKE_SOURCE_DIR}/third_party/shape-domain/*")
file(GLOB_RECURSE rust_inputs CONFIGURE_DEPENDS "${DECK_SHAPE_SOURCE}/crates/*/src/*.rs" "${DECK_SHAPE_SOURCE}/crates/*/Cargo.toml" "${DECK_SHAPE_SOURCE}/crates/*/build.rs")
add_custom_command(OUTPUT "${bridge_archive}"
    BYPRODUCTS "${bridge_include}/rust/cxx.h" "${bridge_include}/shape-desktop-bridge/src/lib.rs.h"
    COMMAND ${cargo_environment} "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/scripts/build_shape_bridge.py"
        --source "${DECK_SHAPE_SOURCE}" --workspace-root "${CMAKE_SOURCE_DIR}" --target "${bridge_target}" --include "${bridge_include}"
        --cargo "${DECK_CARGO_EXECUTABLE}" ${release_argument}
    DEPENDS ${rust_inputs} ${local_cardkit_inputs} "${CMAKE_SOURCE_DIR}/Cargo.lock" "${CMAKE_SOURCE_DIR}/Cargo.toml" "${CMAKE_SOURCE_DIR}/scripts/build_shape_bridge.py" "${DECK_SHAPE_SOURCE}/Cargo.lock"
    VERBATIM)
add_custom_target(deck-rust-bridge-build DEPENDS "${bridge_archive}")
add_library(deck-rust-bridge STATIC IMPORTED GLOBAL)
set_target_properties(deck-rust-bridge PROPERTIES IMPORTED_LOCATION "${bridge_archive}")
add_dependencies(deck-rust-bridge deck-rust-bridge-build)
file(GLOB_RECURSE cli_inputs CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/apps/deck-cli/src/*.rs" "${CMAKE_SOURCE_DIR}/apps/deck-cli/Cargo.toml")
add_custom_command(OUTPUT "${cli_binary}"
    COMMAND ${cargo_environment} "${DECK_CARGO_EXECUTABLE}" build --locked --manifest-path "${CMAKE_SOURCE_DIR}/Cargo.toml"
        -p deck-cli --target-dir "${cargo_target}" ${release_argument}
    DEPENDS ${cli_inputs} ${local_cardkit_inputs} "${CMAKE_SOURCE_DIR}/Cargo.toml" "${CMAKE_SOURCE_DIR}/Cargo.lock"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" VERBATIM)
add_custom_target(deck-cli-build DEPENDS "${cli_binary}")
set(deck_shape_adapter "${CMAKE_CURRENT_BINARY_DIR}/shape-desktop")
set(stage_shape_backend "${CMAKE_SOURCE_DIR}/scripts/stage_shape_desktop_backend.py")
set(adapter_names desktop_backend.cpp desktop_backend.hpp card_kit_controller.cpp
    card_kit_controller.hpp audio_preview_controller.cpp material_edit_controller.cpp)
set(adapter_sources ${adapter_names})
set(adapter_inputs ${adapter_names})
list(TRANSFORM adapter_sources PREPEND "${deck_shape_adapter}/")
list(TRANSFORM adapter_inputs PREPEND "${upstream}/src/")
add_custom_command(OUTPUT ${adapter_sources}
    COMMAND "${Python3_EXECUTABLE}" "${stage_shape_backend}" "${upstream}/src" "${deck_shape_adapter}"
    DEPENDS "${stage_shape_backend}" ${adapter_inputs}
    VERBATIM)
qt_add_executable(deck-desktop
    src/main.cpp src/deck_cli_client.cpp src/deck_cli_client.hpp
    src/icon_image_provider.cpp src/icon_image_provider.hpp
    src/card_draft_assistant.cpp src/card_draft_assistant.hpp
    src/card_layout_preset_store.cpp src/card_layout_preset_store.hpp
    src/deck_document_controller.cpp src/deck_document_controller.hpp
    src/deck_exchange_controller.cpp src/deck_exchange_controller.hpp
    src/external_image_task_controller.cpp src/external_image_task_controller.hpp
    src/pdf_command.cpp src/pdf_command.hpp src/process_liveness.cpp src/process_liveness.hpp
    src/card_print_export.cpp src/card_print_export.hpp
    src/card_preview_controller.cpp src/card_preview_controller.hpp
    src/card_version_save.cpp
    src/card_layout_preview.cpp src/card_layout_preview.hpp
    src/screen_color_picker.cpp src/screen_color_picker.hpp
    src/codex_artwork_controller.cpp src/codex_artwork_controller.hpp
    src/codex_cli_settings.cpp src/codex_cli_settings.hpp
    src/codex_chat_controller.cpp src/codex_chat_controller.hpp
    src/codex_chat_input.cpp src/codex_chat_input.hpp
    src/codex_conversation_store.cpp src/codex_conversation_store.hpp
    tests/deck_native_smoke.cpp tests/deck_native_smoke.hpp
    tests/card_draft_assistant_smoke.cpp tests/card_draft_assistant_smoke.hpp
    tests/card_layout_preset_store_smoke.cpp tests/card_layout_preset_store_smoke.hpp
    tests/card_layout_workflow_smoke.cpp tests/card_layout_workflow_smoke.hpp
    tests/card_block_workflow_smoke.cpp tests/card_block_workflow_smoke.hpp
    tests/codex_chat_smoke.cpp tests/codex_chat_smoke.hpp
    tests/codex_conversation_store_smoke.cpp tests/codex_conversation_store_smoke.hpp
    tests/card_chat_workflow_smoke.cpp tests/card_chat_workflow_smoke.hpp
    ${adapter_sources}
    src/card_print_controller.cpp src/card_print_controller.hpp
    "${upstream}/src/material_edit_controller.hpp" "${upstream}/src/audio_preview_controller.hpp"
    "${upstream}/src/image_preview_provider.cpp" "${upstream}/src/image_preview_provider.hpp"
    "${upstream}/src/ui_preferences.cpp" "${upstream}/src/ui_preferences.hpp")
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
file(GLOB_RECURSE icons CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "icons/*.svg")
qt_add_qml_module(deck-desktop URI Shape.Desktop VERSION 1.0
    QML_FILES qml/DeckWindow.qml qml/Theme.qml
        qml/components/CardKitWorkspace.qml qml/components/CardLayoutOptions.qml
        qml/components/CardDraftHistory.qml
        qml/components/CardImageIntakeDialog.qml qml/components/CardPrintDialog.qml
        qml/components/CardListImport.js qml/components/CardDraftDialog.qml qml/components/MaterialEditWorkspace.qml qml/components/ImageCompareWorkspace.qml
        qml/components/ShapeButton.qml qml/components/ShapeTextField.qml
        qml/components/ShapeDisclosure.qml
        qml/components/ShapeTextArea.qml qml/components/ShapeTextEditor.qml
        qml/components/ShapeComboBox.qml qml/components/ShapeDialog.qml
        qml/components/ShapeIcon.qml qml/components/ShapeIconButton.qml
        qml/components/ShapeSpinBox.qml qml/components/ShapeCheckBox.qml
        qml/components/ShapeMenu.qml qml/components/ShapeMenuItem.qml qml/components/ShapeMenuSeparator.qml
        qml/components/CardLayoutPresets.qml qml/components/CardSheetPresets.qml
        qml/components/CardPresetSaveDialog.qml qml/components/CardLayoutBatchDialog.qml
        qml/components/CardBackEditor.qml qml/components/CardTemplateFields.qml
        qml/components/CardPaletteEditor.qml qml/components/CardColorPicker.qml qml/components/CardPalette.js
        qml/components/CodexArtworkDialog.qml
        qml/components/CodexChatPanel.qml qml/components/CodexModelPicker.qml
        qml/components/CardChatActions.qml qml/components/CardChatPlan.js
        qml/components/CardBlockEditor.qml qml/components/CardBlockOverlay.qml
    RESOURCES ${icons})
# Keep runtime/window branding and the macOS bundle on the same approved artwork.
qt_add_resources(deck-desktop deck-app-branding
    PREFIX "/branding"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/assets"
    FILES assets/app-icon.png)
if(APPLE)
    enable_language(OBJCXX)
    target_sources(deck-desktop PRIVATE "${upstream}/src/mac_titlebar.mm" "${upstream}/src/mac_titlebar.hpp"
        src/mac_screen_color_picker.mm)
    set_target_properties(deck-desktop PROPERTIES OBJCXX_STANDARD 20 OBJCXX_STANDARD_REQUIRED YES)
    find_library(DECK_APPKIT_FRAMEWORK AppKit REQUIRED)
    target_link_libraries(deck-desktop PRIVATE "${DECK_APPKIT_FRAMEWORK}")
    set(DECK_APP_ICON_FILE "${CMAKE_CURRENT_SOURCE_DIR}/assets/app-icon.icns")
    set_source_files_properties("${DECK_APP_ICON_FILE}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    target_sources(deck-desktop PRIVATE "${DECK_APP_ICON_FILE}")
    set_target_properties(deck-desktop PROPERTIES MACOSX_BUNDLE_ICON_FILE "app-icon.icns")
endif()

qt_add_translations(deck-desktop TS_FILES translations/shape_zh_CN.ts RESOURCE_PREFIX "/translations"
    LUPDATE_OPTIONS -no-obsolete -locations none LRELEASE_OPTIONS -nounfinished)
target_compile_features(deck-desktop PRIVATE cxx_std_20)
target_compile_definitions(deck-desktop PRIVATE DECK_APP_VERSION="${PROJECT_VERSION}")
target_include_directories(deck-desktop PRIVATE src tests "${deck_shape_adapter}" "${upstream}/src" "${bridge_include}")
target_link_libraries(deck-desktop PRIVATE Qt6::Quick Qt6::QuickControls2 Qt6::Concurrent Qt6::Multimedia Qt6::Svg deck-rust-bridge Threads::Threads ${CMAKE_DL_LIBS})
add_dependencies(deck-desktop deck-rust-bridge-build deck-cli-build)
if(MSVC)
    target_compile_options(deck-desktop PRIVATE /W4 /permissive-)
else()
    target_compile_options(deck-desktop PRIVATE -Wall -Wextra -Wpedantic)
endif()
set_target_properties(deck-desktop PROPERTIES MACOSX_BUNDLE TRUE WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE_BUNDLE_NAME "Deck" MACOSX_BUNDLE_GUI_IDENTIFIER "dev.glenzli.deck"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}")
add_custom_target(deck-package-cli ALL COMMAND "${CMAKE_COMMAND}" -E copy_if_different
    "${cli_binary}" "$<TARGET_FILE_DIR:deck-desktop>/deck-cli${CMAKE_EXECUTABLE_SUFFIX}"
    DEPENDS deck-desktop deck-cli-build "${cli_binary}" VERBATIM)
install(TARGETS deck-desktop BUNDLE DESTINATION . RUNTIME DESTINATION bin)
install(PROGRAMS "${cli_binary}" DESTINATION bin)
if(BUILD_TESTING)
    add_test(NAME deck-native-smoke COMMAND $<TARGET_FILE:deck-desktop> --smoke-native)
    set_tests_properties(deck-native-smoke PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120
        FAIL_REGULAR_EXPRESSION "QQml;ReferenceError;TypeError;Binding loop;failed to load;Cannot open: qrc:")
endif()
