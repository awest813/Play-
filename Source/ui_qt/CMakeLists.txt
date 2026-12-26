cmake_minimum_required(VERSION 3.18)

set(CMAKE_MODULE_PATH
	${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Dependencies/cmake-modules
	${CMAKE_MODULE_PATH}
)
include(Header)

project(PlayUI)

add_definitions(-DPLAY_VERSION="${PROJECT_Version}")

set(USE_GSH_VULKAN OFF)
find_package(Vulkan)
if(Vulkan_FOUND)
	set(USE_GSH_VULKAN ON)
	message("Building with Vulkan support.")
else()
	message("Building without Vulkan support. If you want to enable Vulkan, please make sure VULKAN_SDK is set.")
endif()

if(NOT TARGET PlayCore)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../
		${CMAKE_CURRENT_BINARY_DIR}/Source
	)
endif()
list(APPEND UI_QT_PROJECT_LIBS PlayCore)

if(NOT TARGET gsh_opengl)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../gs/GSH_OpenGL
		${CMAKE_CURRENT_BINARY_DIR}/gs/GSH_OpenGL
	)
endif()
list(INSERT UI_QT_PROJECT_LIBS 0 gsh_opengl)

if(USE_GSH_VULKAN)
	if(NOT TARGET gsh_vulkan)
		add_subdirectory(
			${CMAKE_CURRENT_SOURCE_DIR}/../gs/GSH_Vulkan
			${CMAKE_CURRENT_BINARY_DIR}/gs/GSH_Vulkan
		)
	endif()
	list(INSERT UI_QT_PROJECT_LIBS 0 gsh_vulkan)
	list(APPEND UI_QT_DEFINITIONS_LIST HAS_GSH_VULKAN=1)
	set(GSH_VULKAN_QT_SRC
		GSH_VulkanQt.cpp
		GSH_VulkanQt.h
		vulkanwindow.cpp
		vulkanwindow.h
	)
	set(GSH_VULKAN_QT_MOC
		vulkanwindow.h
	)
endif()

if(TARGET_PLATFORM_UNIX)
	list(APPEND UI_QT_PROJECT_LIBS "-static-libgcc")
	list(APPEND UI_QT_PROJECT_LIBS "-static-libstdc++")
endif()

if(NOT TARGET sh_sdl3)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../sound/SH_SDL3
		${CMAKE_CURRENT_BINARY_DIR}/SH_SDL3
	)
endif()
list(APPEND UI_QT_PROJECT_LIBS sh_sdl3)

if(NOT TARGET input_sdl3)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../input/InputProviderSDL3
		${CMAKE_CURRENT_BINARY_DIR}/InputProviderSDL3
	)
endif()
list(INSERT UI_QT_PROJECT_LIBS 0 input_sdl3)

if(NOT TARGET ui_shared)
	add_subdirectory(
		${CMAKE_CURRENT_SOURCE_DIR}/../ui_shared
		${CMAKE_CURRENT_BINARY_DIR}/ui_shared
	)
endif()
list(APPEND UI_QT_PROJECT_LIBS ui_shared)

# The frontend is a library, so that its tests can use it. The program adds
# main.cpp and what must be linked into it directly.
set(PLAY_SOURCES
	main.cpp
)
set(QT_SOURCES
	ControllerConfig/controllerconfigdialog.cpp
	ControllerConfig/controllerconfigdialog.h
	ControllerConfig/inputbindingmodel.cpp
	ControllerConfig/inputbindingmodel.h
	ControllerConfig/inputeventselectiondialog.cpp
	ControllerConfig/inputeventselectiondialog.h
	Library/CoverCache.cpp
	Library/CoverCache.h
	Library/LibraryDelegate.cpp
	Library/LibraryDelegate.h
	Library/LibraryDetails.cpp
	Library/LibraryDetails.h
	Library/LibraryFolders.cpp
	Library/LibraryFolders.h
	Library/LibraryGamepad.cpp
	Library/LibraryGamepad.h
	Library/LibraryModel.cpp
	Library/LibraryModel.h
	Library/LibraryTheme.cpp
	Library/LibraryTheme.h
	Library/LibraryView.cpp
	Library/LibraryView.h
	mainwindow.cpp
	mainwindow.h
	ContinuationChecker.cpp
	ContinuationChecker.h
	ElidedLabel.cpp
	ElidedLabel.h
	GSH_OpenGLQt.cpp
	GSH_OpenGLQt.h
	InputProviderQtKey.cpp
	InputProviderQtKey.h
	InputProviderQtMouse.cpp
	InputProviderQtMouse.h
	savestatemanagerdialog.cpp
	savestatemanagerdialog.h
	SessionController.cpp
	SessionController.h
	SettingEditor.cpp
	SettingEditor.h
	settingsdialog.cpp
	settingsdialog.h
	compatibilityreportdialog.cpp
	compatibilityreportdialog.h
	FileOpenFilter.cpp
	FileOpenFilter.h
	gamesettingsdialog.cpp
	gamesettingsdialog.h
	openglwindow.cpp
	openglwindow.h
	outputwindow.cpp
	outputwindow.h
	memorycardmanagerdialog.cpp
	memorycardmanagerdialog.h
	PreferenceDefs.h
	QStringUtils.cpp
	QStringUtils.h
	QtUtils.cpp
	QtUtils.h
	vfsmanagerdialog.cpp
	vfsmanagerdialog.h
	vfsmodel.cpp
	vfsmodel.h
	vfsdiscselectordialog.cpp
	vfsdiscselectordialog.h
	VfsDevice.cpp
	VfsDevice.h
	${GSH_VULKAN_QT_SRC}
)
if(ENABLE_AMAZON_S3)
	set(QT_SOURCES
		${QT_SOURCES}
		S3FileBrowser.cpp
		S3FileBrowser.h
	)
	set(AMAZON_S3_QT_MOC
		S3FileBrowser.h
	)
endif()
if(TARGET_PLATFORM_WIN32)
	if(NOT TARGET Framework_Win32)
		add_subdirectory(
			${CMAKE_CURRENT_SOURCE_DIR}/../../deps/Framework/build_cmake/FrameworkWin32
			${CMAKE_CURRENT_BINARY_DIR}/Framework_Win32
		)
	endif()
	list(APPEND UI_QT_PROJECT_LIBS Framework_Win32)

	if(TARGET_PLATFORM_WIN32_X86)
		set(MANIFEST win32/Play-x86.manifest)
	else()
		set(MANIFEST win32/Play-x64.manifest)
	endif()

	set(RESOURCE_FILE win32/Resources/Res.rc)
	set(CMAKE_RC_FLAGS "/d PLAY_VERSION=${PROJECT_Version}")

	set(PLAY_SOURCES
		${PLAY_SOURCES}
		${RESOURCE_FILE}
		${MANIFEST}
	)
endif()
	
if(DEBUGGER_INCLUDED)
	if(NOT TARGET PlayDebugSupport)
		add_subdirectory(
			${CMAKE_CURRENT_SOURCE_DIR}/DebugSupport
			${CMAKE_CURRENT_BINARY_DIR}/PlayDebugSupport
		)
	endif()
	list(APPEND UI_QT_PROJECT_LIBS PlayDebugSupport)
endif()
	
set(QT_MOC_HEADERS
	ControllerConfig/controllerconfigdialog.h
	ControllerConfig/inputbindingmodel.h
	ControllerConfig/inputeventselectiondialog.h
	Library/CoverCache.h
	Library/LibraryDelegate.h
	Library/LibraryDetails.h
	Library/LibraryGamepad.h
	Library/LibraryModel.h
	Library/LibraryView.h
	mainwindow.h
	ContinuationChecker.h
	ElidedLabel.h
	savestatemanagerdialog.h
	SessionController.h
	SettingEditor.h
	settingsdialog.h
	compatibilityreportdialog.h
	FileOpenFilter.h
	gamesettingsdialog.h
	openglwindow.h
	outputwindow.h
	memorycardmanagerdialog.h
	vfsmanagerdialog.h
	vfsmodel.h
	vfsdiscselectordialog.h
	${AMAZON_S3_QT_MOC}
	${GSH_VULKAN_QT_MOC}
)

set(QT_UIS
	Qt_ui/controllerconfigdialog.ui
	Qt_ui/debugdockmenu.ui
	Qt_ui/debugmenu.ui
	Qt_ui/inputeventselectiondialog.ui
	Qt_ui/mainwindow.ui
	Qt_ui/memorycardmanager.ui
	Qt_ui/s3filebrowser.ui
	Qt_ui/vfsmanagerdialog.ui
	Qt_ui/vfsdiscselectordialog.ui
)

set(QT_RESOURCES
	Qt_ui/resources.qrc
)

set(QT_COMPONENTS Widgets Core)

find_package(Qt6 COMPONENTS ${QT_COMPONENTS})
if(NOT Qt6_FOUND)
	if(TARGET_PLATFORM_UNIX)
		list(APPEND QT_COMPONENTS X11Extras)
	endif()

	find_package(Qt5 REQUIRED COMPONENTS ${QT_COMPONENTS})
endif()

list(APPEND UI_QT_PROJECT_LIBS Qt::Widgets Qt::Core)
if(TARGET_PLATFORM_UNIX AND Qt5_FOUND)
	list(APPEND UI_QT_PROJECT_LIBS Qt::X11Extras)
endif()

add_definitions(${QT_DEFINITIONS})

QT_ADD_RESOURCES(QT_RES_SOURCES ${QT_RESOURCES})
QT_WRAP_UI(QT_UI_HEADERS ${QT_UIS})
QT_WRAP_CPP(QT_MOC_SRCS ${QT_MOC_HEADERS})

add_library(play_qt STATIC ${QT_SOURCES} ${QT_MOC_SRCS} ${QT_UI_HEADERS})

if(TARGET_PLATFORM_MACOS)
	target_sources(play_qt PRIVATE
		macos/DisplaySleepBlocker.cpp
		macos/DisplaySleepBlocker.h
		macos/LayerFromView.mm
		macos/LayerFromView.h
	)
	FILE(GLOB ARCADE_DEFS ${CMAKE_CURRENT_SOURCE_DIR}/../../arcadedefs/*.arcadedef)
	set(OSX_RES
		${CMAKE_CURRENT_SOURCE_DIR}/macos/AppIcon.icns
		${CMAKE_CURRENT_SOURCE_DIR}/../../GameConfig.xml
	)
	if(DEBUGGER_INCLUDED)
		list(APPEND OSX_RES ${CMAKE_CURRENT_SOURCE_DIR}/../../ee_functions.xml)
	endif()
	if(USE_GSH_VULKAN)
		cmake_path(GET Vulkan_LIBRARY PARENT_PATH VULKAN_LIB_DIR)
		list(APPEND OSX_RES ${VULKAN_LIB_DIR}/libMoltenVK.dylib)
		list(APPEND UI_QT_PROJECT_LIBS "-framework QuartzCore")
	endif()
	add_executable(Play MACOSX_BUNDLE ${PLAY_SOURCES} ${QT_RES_SOURCES} ${OSX_RES} ${ARCADE_DEFS})
	# Set a custom plist file for the app bundle
	# NOTE: for these values to be used Info.plist has to be edited
	# NOTE: from cmake 3.7.0 you can use %b for month name abbreviations
	string(TIMESTAMP DATE "%Y.%m.%d")
	# The bundled Qt can need a later system than the code does
	set(PLAY_MACOS_MINIMUM_VERSION ${CMAKE_OSX_DEPLOYMENT_TARGET})
	if(DEFINED QT_SUPPORTED_MIN_MACOS_VERSION AND (QT_SUPPORTED_MIN_MACOS_VERSION VERSION_GREATER PLAY_MACOS_MINIMUM_VERSION))
		set(PLAY_MACOS_MINIMUM_VERSION ${QT_SUPPORTED_MIN_MACOS_VERSION})
	endif()
	message(STATUS "The app needs macOS ${PLAY_MACOS_MINIMUM_VERSION}")
	set_target_properties(
		Play
		PROPERTIES
			MACOSX_BUNDLE_INFO_STRING "${PROJECT_NAME}"
			MACOSX_BUNDLE_GUI_IDENTIFIER "com.virtualapplications.Play"
			MACOSX_BUNDLE_LONG_VERSION_STRING "${PROJECT_NAME} Version ${PROJECT_Version}"
			MACOSX_BUNDLE_BUNDLE_NAME ${PROJECT_NAME}
			MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_Version}"
			MACOSX_BUNDLE_BUNDLE_VERSION ${DATE}
			MACOSX_BUNDLE_COPYRIGHT "© Virtual Applications, 2019"
			MACOSX_BUNDLE_ICON_FILE "AppIcon.icns"
			MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/macos/Info.plist.in"
		RESOURCE "${OSX_RES}"
	)
	SET_SOURCE_FILES_PROPERTIES(${ARCADE_DEFS} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources/arcadedefs")
	list(APPEND UI_QT_PROJECT_LIBS "-framework IOKit -framework CoreFoundation")
elseif(TARGET_PLATFORM_WIN32)
	add_executable(Play WIN32 ${PLAY_SOURCES} ${QT_RES_SOURCES})
elseif(TARGET_PLATFORM_UNIX)
	add_executable(Play ${PLAY_SOURCES} ${QT_RES_SOURCES})

	install(TARGETS Play DESTINATION ${CMAKE_INSTALL_BINDIR}
		PERMISSIONS OWNER_EXECUTE OWNER_WRITE OWNER_READ GROUP_EXECUTE GROUP_READ WORLD_EXECUTE WORLD_READ
		RENAME Play
	)
	install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/../../icons/icon_base_512x512.png
		DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/512x512/apps
		RENAME org.purei.Play.png
	)
	install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/../../icons/icon.svg
		DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/scalable/apps
		RENAME org.purei.Play.svg
	)
	install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/../../installer_unix/org.purei.Play.desktop
		DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/applications
	)
	install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/../../installer_unix/org.purei.Play.metainfo.xml
		DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/metainfo
	)
	FILE(GLOB ARCADE_DEFS ${CMAKE_CURRENT_SOURCE_DIR}/../../arcadedefs/*.arcadedef)
	install(FILES ${ARCADE_DEFS}
		DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/arcadedefs
	)
	if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../../states.db")
		install(FILES ${CMAKE_CURRENT_SOURCE_DIR}/../../states.db
			DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/
		)
	else()
		message(WARNING "didn't find states.db")
	endif()
else()
	add_executable(Play ${PLAY_SOURCES} ${QT_RES_SOURCES})
endif()

target_link_libraries(play_qt PUBLIC ${UI_QT_PROJECT_LIBS})
target_compile_definitions(play_qt PUBLIC ${UI_QT_DEFINITIONS_LIST})
target_include_directories(play_qt PUBLIC
	./
	../../
	${CMAKE_CURRENT_BINARY_DIR}
)
target_link_libraries(Play play_qt)

if(BUILD_TESTS AND UNIX)
	add_subdirectory(Tests)
endif()

if(TARGET_PLATFORM_WIN32)
	find_program(WINDEPLOYQT_EXE windeployqt HINTS "${QT_BINARY_DIRECTORY}")
	add_custom_command(TARGET Play POST_BUILD
		COMMAND "${WINDEPLOYQT_EXE}" $<IF:$<CONFIG:Debug>,--debug,--release>
									 --no-translations
									 --no-compiler-runtime
									 "$<TARGET_FILE:Play>"
	)
endif()
