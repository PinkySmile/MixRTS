cmake_minimum_required(VERSION 4.1)
project(MixRTS CXX)

set(CMAKE_CXX_STANDARD 20)

message("${CMAKE_OBJCOPY} ${CMAKE_STRIP}")
add_compile_definitions(_USE_MATH_DEFINES)

if (CMAKE_SYSTEM_NAME STREQUAL Emscripten)
	set(BUILD_STATIC ON)
	set(WEB_BUILD ON)
	# Dirty hack for emscripten
	set(SFML_DIR "${CMAKE_PREFIX_PATH}/lib/cmake/SFML")
	set(FLAC_DIR "${CMAKE_PREFIX_PATH}/lib/cmake/FLAC")
	set(Freetype_DIR "${CMAKE_PREFIX_PATH}/lib/cmake/freetype")
	set(Ogg_DIR "${CMAKE_PREFIX_PATH}/lib/cmake/Ogg")
	set(Vorbis_DIR "${CMAKE_PREFIX_PATH}/lib/cmake/Vorbis")
	set(TGUI_DIR "${CMAKE_PREFIX_PATH}/lib/cmake/TGUI")

	# Suppress warning in json library
	set(MIXRTS_EMSCRIPTEN_TARGET_COMPILE_OPTIONS_DEBUG -g3 -gsource-map -Og)
	set(MIXRTS_EMSCRIPTEN_TARGET_COMPILE_OPTIONS_RELEASE -O3)
	set(MIXRTS_EMSCRIPTEN_TARGET_LINK_OPTIONS_DEBUG -g3 -gsource-map -sASSERTIONS=2 -sCHECK_NULL_WRITES=1 -sSTACK_OVERFLOW_CHECK=1 -sWEBSOCKET_DEBUG) # -sSAFE_HEAP=1
	set(MIXRTS_EMSCRIPTEN_TARGET_LINK_OPTIONS_RELEASE -O3)
	set(MIXRTS_EMSCRIPTEN_TARGET_LINK_OPTIONS_ASYNCIFY -sASYNCIFY=1) #-sASYNCIFY_IGNORE_INDIRECT=1)

	if (CMAKE_BUILD_TYPE STREQUAL Debug)
		set(MIXRTS_EMSCRIPTEN_TARGET_COMPILE_OPTIONS ${MIXRTS_EMSCRIPTEN_TARGET_COMPILE_OPTIONS_DEBUG})
		set(MIXRTS_EMSCRIPTEN_TARGET_LINK_OPTIONS ${MIXRTS_EMSCRIPTEN_TARGET_LINK_OPTIONS_DEBUG})
	else()
		set(MIXRTS_EMSCRIPTEN_TARGET_COMPILE_OPTIONS ${MIXRTS_EMSCRIPTEN_TARGET_COMPILE_OPTIONS_RELEASE})
		set(MIXRTS_EMSCRIPTEN_TARGET_LINK_OPTIONS ${MIXRTS_EMSCRIPTEN_TARGET_LINK_OPTIONS_RELEASE})
	endif()

	set(MIXRTS_EMSCRIPTEN_TARGET_COMPILE_OPTIONS
		${MIXRTS_EMSCRIPTEN_TARGET_COMPILE_OPTIONS}
		#-pthread
		--use-port=freetype
		-fwasm-exceptions
	)
	set(MIXRTS_EMSCRIPTEN_TARGET_LINK_OPTIONS
		${MIXRTS_EMSCRIPTEN_TARGET_LINK_OPTIONS}

		${MIXRTS_EMSCRIPTEN_TARGET_LINK_OPTIONS_ASYNCIFY}

		#-pthread                            # Enable threading support

		-fwasm-exceptions
		-Wno-limited-postlink-optimizations # warning: running limited binaryen optimizations because DWARF info requested (or indirectly required)
		-Wno-pthreads-mem-growth            # warning: -pthread + ALLOW_MEMORY_GROWTH may run non-wasm code slowly, see https://github.com/WebAssembly/design/issues/1271

		-sNO_EXIT_RUNTIME=1
		-sEXPORTED_RUNTIME_METHODS=HEAPF32
		-sALLOW_MEMORY_GROWTH=1             # Grow the memory arrays at runtime
		-sFETCH=1                           # Enables `emscripten_fetch` API
		-sFORCE_FILESYSTEM=1                # Makes full filesystem support be included
		-sFULL_ES2=1                        # Forces support for all GLES2 features, not just the WebGL-friendly subset
		-sMAX_WEBGL_VERSION=1               # Specifies the highest WebGL version to target
		-sMIN_WEBGL_VERSION=1               # Specifies the lowest WebGL version to target
		-sSTACK_SIZE=8mb                    # Set the total stack size
		#-sUSE_PTHREADS=1                    # Enable threading support
		-sWASM=1                            # Compile code to WebAssembly

		-sGL_EXPLICIT_UNIFORM_LOCATION=1  # TODO P0:
		-sGL_EXPLICIT_UNIFORM_BINDING=1   # TODO P0:

		--bind
		--embed-file ${CMAKE_SOURCE_DIR}/mods/@/mods
		-sTOTAL_MEMORY=512mb

		--shell-file=${CMAKE_SOURCE_DIR}/shell.html
	)

	set(CMAKE_EXECUTABLE_SUFFIX ".html")
	add_compile_options(${MIXRTS_EMSCRIPTEN_TARGET_COMPILE_OPTIONS})
	add_link_options(${MIXRTS_EMSCRIPTEN_TARGET_LINK_OPTIONS})
else ()
	set(WEB_BUILD OFF)
endif ()
if (BUILD_STATIC)
	set(TGUI_SHARED_LIBS OFF)
	set(SFML_STATIC_LIBRARIES ON)
else()
	set(TGUI_SHARED_LIBS ON)
	set(SFML_STATIC_LIBRARIES OFF)
endif()
find_package(TGUI 1.9 REQUIRED)
find_package(SFML 3.1 REQUIRED COMPONENTS Graphics Audio Network)
include_directories(thirdparty src/Engine src/Engine/SFML)

if (CMAKE_BUILD_TYPE STREQUAL Debug)
	option(DEBUG_FEATURES ON)
else ()
	option(DEBUG_FEATURES OFF)
	if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		if (WIN32)
			add_link_options(-mwindows)
		endif()
	endif ()
endif ()
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	add_compile_options(-W -Wall -Wextra)
endif ()
if (DEBUG_FEATURES)
	add_compile_definitions(_DEBUG=1)
else ()
	add_compile_definitions(NDEBUG=1)
endif ()
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND NOT NO_SHORTEN_PATHS)
	add_compile_options("-fmacro-prefix-map=${CMAKE_SOURCE_DIR}=/MixRTS")
	add_compile_options("-fmacro-prefix-map=${CMAKE_BINARY_DIR}/_deps/=/")
	add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=/MixRTS")
	add_compile_options("-ffile-prefix-map=${CMAKE_BINARY_DIR}/_deps/=/")
	add_compile_options("-fdebug-prefix-map=${CMAKE_SOURCE_DIR}=/MixRTS")
	add_compile_options("-fdebug-prefix-map=${CMAKE_BINARY_DIR}/_deps/=/")
	add_link_options("-fdebug-prefix-map=${CMAKE_SOURCE_DIR}=/MixRTS")
	add_link_options("-fdebug-prefix-map=${CMAKE_BINARY_DIR}/_deps/=/")
endif ()
set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
if (ASAN)
	add_compile_options(-fsanitize=address)
	add_compile_options(-fsanitize=undefined)
	add_compile_options(-fsanitize=float-divide-by-zero)
	add_compile_options(-fsanitize-address-use-after-scope)
	add_link_options(-fsanitize=address)
	add_link_options(-fsanitize=undefined)
	add_link_options(-fsanitize=float-divide-by-zero)
	add_link_options(-fsanitize-address-use-after-scope)
endif ()
if (TSAN)
	add_compile_options(-fsanitize=thread)
	add_compile_options(-fsanitize=undefined)
	add_compile_options(-fsanitize=float-divide-by-zero)
	add_compile_options(-fsanitize-address-use-after-scope)
	add_link_options(-fsanitize=thread)
	add_link_options(-fsanitize=undefined)
	add_link_options(-fsanitize=float-divide-by-zero)
	add_link_options(-fsanitize-address-use-after-scope)
endif ()

# When set, GoogleTest is not downloaded/built and the MixRTS-tests target is not
# built at all.
option(NO_TEST "Disable fetching GoogleTest and building the test target" OFF)
option(NO_TRACE "Disable fetching cpptrace" OFF)
option(NO_PROFILER "Compile out the scoped profiler" OFF)
if (NO_PROFILER)
	add_compile_definitions(NO_PROFILER)
endif ()

if (NOT NO_TRACE)
	include(FetchContent)
	FetchContent_Declare(
		cpptrace
		GIT_REPOSITORY https://github.com/jeremy-rifkin/cpptrace.git
		GIT_TAG        v1.0.4
	)
	set(CPPTRACE_DISABLE_CXX_20_MODULES ON)
	if (WIN32)
		set(CPPTRACE_GET_SYMBOLS_WITH_LIBBACKTRACE ON CACHE BOOL "" FORCE)
	endif ()
	set(CPPTRACE_UNWIND_WITH_LIBUNWIND ON CACHE BOOL "" FORCE)
	FetchContent_MakeAvailable(cpptrace)
	set(EXTRA_LIBS cpptrace::cpptrace)
else (NOT NO_TRACE)
	add_compile_definitions(NO_TRACE)
	set(EXTRA_SOURCES src/Game/Debug/CrashNone.cpp)
endif (NOT NO_TRACE)

find_package(Lua 5.4 REQUIRED)
include_directories(${LUA_INCLUDE_DIR})
add_compile_definitions(LUA_VERSION_STRING="${LUA_VERSION_STRING}")
add_subdirectory(sol2)

if (NOT NO_TEST)
	FetchContent_Declare(
		googletest
		GIT_REPOSITORY https://github.com/google/googletest.git
		GIT_TAG        v1.15.2
	)
	set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
	set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
	set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
	FetchContent_MakeAvailable(googletest)
	enable_testing()
endif ()


if (WIN32)
	set(EXTRA_LIBS ${EXTRA_LIBS} ntdll dbghelp)
	if (NOT NO_TRACE)
		set(EXTRA_SOURCES src/Game/Debug/CrashWindows.cpp src/Game/Debug/CrashHandlerMain.cpp)
	endif (NOT NO_TRACE)
else ()
	if (NOT NO_TRACE)
		set(EXTRA_SOURCES src/Game/Debug/CrashUnix.cpp src/Game/Debug/CrashHandlerMain.cpp)
	endif (NOT NO_TRACE)
endif()

function (_attach_release_debug_split target_name)
	if (NOT CMAKE_BUILD_TYPE STREQUAL "Release")
		return()
	endif()

	if (NOT MINGW AND NOT (UNIX AND NOT APPLE))
		target_compile_options("${target_name}" PRIVATE -O2)
		return()
	endif()

	if (NOT CMAKE_OBJCOPY OR NOT CMAKE_STRIP)
		message(WARNING "_attach_release_debug_split: CMAKE_OBJCOPY or CMAKE_STRIP not found; skipping split debug for ${target_name}")
		return()
	endif()

	target_compile_options("${target_name}" PRIVATE -O2 -g)
	target_link_options("${target_name}" PRIVATE -Wl,--build-id)

	set(target_file "$<TARGET_FILE:${target_name}>")
	set(debug_file "${target_file}.debug")

	add_custom_command(
		TARGET "${target_name}" POST_BUILD
		COMMAND "${CMAKE_COMMAND}" -E rm -f "${debug_file}"
		COMMAND "${CMAKE_OBJCOPY}" --only-keep-debug "${target_file}" "${debug_file}"
		COMMAND "${CMAKE_STRIP}" --strip-unneeded "${target_file}"
		COMMAND "${CMAKE_OBJCOPY}" "--add-gnu-debuglink=${debug_file}" "${target_file}"
		VERBATIM
	)
	set_property(
		TARGET "${target_name}" APPEND PROPERTY
		ADDITIONAL_CLEAN_FILES "${debug_file}"
	)
endfunction()

macro (add_executable name)
	_add_executable(${name} ${ARGN})
	_attach_release_debug_split(${name})
endmacro()

macro(add_library name)
	_add_library("${name}" ${ARGN})

	# Skip keyword-led forms that do not create a normal buildable target in this scope
	if(NOT "${name}" MATCHES "^(ALIAS|IMPORTED|INTERFACE|OBJECT)$" AND TARGET "${name}")
		get_target_property(_aliased "${name}" ALIASED_TARGET)
		get_target_property(_imported "${name}" IMPORTED)
		get_target_property(_target_type "${name}" TYPE)

		if(NOT _aliased AND NOT _imported AND _target_type MATCHES "^(SHARED_LIBRARY|MODULE_LIBRARY|EXECUTABLE)$")
			_attach_release_debug_split("${name}")
		endif()
	endif()
endmacro()

set(MIXRTS_CORE_SOURCES
	src/Engine/Network/Common/Packet.cpp
	src/Engine/Network/Common/Packet.hpp
	src/Engine/Network/Exceptions.hpp
	src/Engine/Network/Lobby/Assets.cpp
	src/Engine/Network/Lobby/Assets.hpp
	src/Engine/Network/Lobby/Connection.cpp
	src/Engine/Network/Lobby/Connection.hpp
	src/Engine/Network/Lobby/ClientConnection.cpp
	src/Engine/Network/Lobby/ClientConnection.hpp
	src/Engine/Network/Lobby/ILobbyConnection.hpp
	src/Engine/Network/Lobby/Packet.cpp
	src/Engine/Network/Lobby/Packet.hpp
	src/Engine/Network/Lobby/ServerConnection.cpp
	src/Engine/Network/Lobby/ServerConnection.hpp
	# src/Engine/Network/Transport/EmWsSocket.cpp
	# src/Engine/Network/Transport/EmWsSocket.hpp
	src/Engine/Network/Transport/TCPTransport.cpp
	src/Engine/Network/Transport/TCPTransport.hpp
	src/Engine/Network/Transport/ForwardTransport.cpp
	src/Engine/Network/Transport/ForwardTransport.hpp
	src/Engine/Network/Transport/ITransport.hpp
	src/Engine/Network/Transport/UdpFrame.cpp
	src/Engine/Network/Transport/UdpFrame.hpp
	src/Engine/Network/Transport/UdpHub.cpp
	src/Engine/Network/Transport/UdpHub.hpp
	src/Engine/Network/Transport/PeerLink.cpp
	src/Engine/Network/Transport/PeerLink.hpp
	src/Engine/Network/Transport/MatchTransport.cpp
	src/Engine/Network/Transport/MatchTransport.hpp
	src/Engine/Network/Game/Packet.cpp
	src/Engine/Network/Game/Packet.hpp
	src/Engine/Network/Game/Connection.cpp
	src/Engine/Network/Game/Connection.hpp
	src/Engine/Network/Game/IGameConnection.hpp
	src/Engine/Network/Game/GameManagerSimulation.cpp
	src/Engine/Network/Game/GameManagerSimulation.hpp
	src/Engine/Network/RollbackMachine.cpp
	src/Engine/Network/RollbackMachine.hpp
	src/Engine/Network/Spectator/SpectatorFeed.cpp
	src/Engine/Network/Spectator/SpectatorFeed.hpp
	src/Engine/Network/Spectator/SpectatorClient.cpp
	src/Engine/Network/Spectator/SpectatorClient.hpp
	src/Engine/Network/Inputs/ITickInput.hpp
	src/Engine/Network/Inputs/LocalInput.cpp
	src/Engine/Network/Inputs/LocalInput.hpp
	src/Engine/Network/Inputs/RemoteInput.cpp
	src/Engine/Network/Inputs/RemoteInput.hpp
	src/Engine/Network/Inputs/DelayInput.cpp
	src/Engine/Network/Inputs/DelayInput.hpp

	src/Engine/Data/Animation.cpp
	src/Engine/Data/Animation.hpp
	src/Engine/Data/ConditionalAnim.cpp
	src/Engine/Data/ConditionalAnim.hpp
	src/Engine/Data/CursorAnimation.cpp
	src/Engine/Data/CursorAnimation.hpp
	src/Engine/Data/Cursor.cpp
	src/Engine/Data/Cursor.hpp
	src/Engine/Data/DetMath.cpp
	src/Engine/Data/DetMath.hpp
	src/Engine/Data/InputTracker.cpp
	src/Engine/Data/InputTracker.hpp
	src/Engine/Data/ReplayInputSimulator.cpp
	src/Engine/Data/ReplayInputSimulator.hpp
	src/Engine/Data/Effect.cpp
	src/Engine/Data/Effect.hpp
	src/Engine/Data/Extra.cpp
	src/Engine/Data/Extra.hpp
	src/Engine/Data/Faction.cpp
	src/Engine/Data/Faction.hpp
	src/Engine/Data/FindPathAStar.cpp
	src/Engine/Data/FindPathCrashAndTurn.cpp
	src/Engine/Data/FindPath.hpp
	src/Engine/Data/GameManager.cpp
	src/Engine/Data/GameManager.hpp
	src/Engine/Data/GameManagerState.cpp
	src/Engine/Data/GridMask.hpp
	src/Engine/Data/JsonLua.cpp
	src/Engine/Data/JsonLua.hpp
	src/Engine/Data/Logger.cpp
	src/Engine/Data/Logger.hpp
	src/Engine/Data/Map.cpp
	src/Engine/Data/Map.hpp
	src/Engine/Data/Spawns.cpp
	src/Engine/Data/Spawns.hpp
	src/Engine/Data/MapState.inl
	src/Engine/Data/Mod.cpp
	src/Engine/Data/Mod.hpp
	src/Engine/Data/ModManager.cpp
	src/Engine/Data/ModManager.hpp
	src/Engine/Data/MultiSound.cpp
	src/Engine/Data/MultiSound.hpp
	src/Engine/Data/Objects/GameObject.cpp
	src/Engine/Data/Objects/GameObjectDebug.cpp
	src/Engine/Data/Objects/GameObject.hpp
	src/Engine/Data/Objects/GameObjectState.cpp
	src/Engine/Data/Objects/Missile.cpp
	src/Engine/Data/Objects/Missile.hpp
	src/Engine/Data/Objects/ObjectFactory.cpp
	src/Engine/Data/Objects/ObjectFactory.hpp
	src/Engine/Data/Objects/ObjectSpawner.cpp
	src/Engine/Data/Objects/ObjectSpawner.hpp
	src/Engine/Data/Player.cpp
	src/Engine/Data/Player.hpp
	src/Engine/Data/PlayerStateSave.cpp
	src/Engine/Data/Projectile.cpp
	src/Engine/Data/Projectile.hpp
	src/Engine/Data/Replay.cpp
	src/Engine/Data/Replay.hpp
	src/Engine/Data/Requirements/IReq.hpp
	src/Engine/Data/Requirements/ReqAndCombinator.cpp
	src/Engine/Data/Requirements/ReqAndCombinator.hpp
	src/Engine/Data/Requirements/ReqConst.cpp
	src/Engine/Data/Requirements/ReqConst.hpp
	src/Engine/Data/Requirements/Req.cpp
	src/Engine/Data/Requirements/Req.hpp
	src/Engine/Data/Requirements/ReqOrCombinator.cpp
	src/Engine/Data/Requirements/ReqOrCombinator.hpp
	src/Engine/Data/SaveState.cpp
	src/Engine/Data/SaveState.hpp
	src/Engine/Data/SharedLibrary.hpp
	src/Engine/Data/StateContext.hpp
	src/Engine/Data/StateRegistry.cpp
	src/Engine/Data/StateRegistry.hpp
	src/Engine/Data/StateStream.hpp
	src/Engine/Data/Upgrade.cpp
	src/Engine/Data/Upgrade.hpp
	src/Engine/Data/Warhead.cpp
	src/Engine/Data/Warhead.hpp
	src/Engine/Data/Weapon.cpp
	src/Engine/Data/Weapon.hpp
	src/Engine/Debug/DebugOptions.hpp
	src/Engine/Debug/DebugOverlay.cpp
	src/Engine/Debug/DebugOverlay.hpp
	src/Engine/Debug/DebugPanel.cpp
	src/Engine/Debug/DebugPanel.hpp
	src/Engine/Debug/Profiler.cpp
	src/Engine/Debug/Profiler.hpp
	src/Engine/forward.hpp
	src/Engine/Resources/Assert.cpp
	src/Engine/Resources/Assert.hpp
	src/Engine/Resources/Game.cpp
	src/Engine/Resources/Game.hpp
	src/Engine/Resources/IScene.hpp
	src/Engine/Resources/RandomWrapper.cpp
	src/Engine/Resources/RandomWrapper.hpp
	src/Engine/Resources/SceneArgument.hpp
	src/Engine/Resources/SceneManager.cpp
	src/Engine/Resources/SceneManager.hpp
	src/Engine/SFML/Color.cpp
	src/Engine/SFML/Color.hpp
	src/Engine/SFML/lib.cpp
	src/Engine/SFML/Screen.cpp
	src/Engine/SFML/Screen.hpp
	src/Engine/SFML/Sound.cpp
	src/Engine/SFML/Sound.hpp
	src/Engine/SFML/SoundManager.cpp
	src/Engine/SFML/SoundManager.hpp
	src/Engine/SFML/Sprite.cpp
	src/Engine/SFML/Sprite.hpp
	src/Engine/SFML/TextureManager.cpp
	src/Engine/SFML/TextureManager.hpp
	src/Engine/UI/BaseUI.cpp
	src/Engine/UI/BaseUI.hpp
	src/Engine/UI/CombinedUI.cpp
	src/Engine/UI/CombinedUI.hpp
	src/Engine/UI/ReplayCombinedUI.cpp
	src/Engine/UI/ReplayCombinedUI.hpp
	src/Engine/UI/RollbackCombinedUI.cpp
	src/Engine/UI/RollbackCombinedUI.hpp
	src/Engine/UI/ActionConversion.cpp
	src/Engine/UI/ActionConversion.hpp
	src/Engine/UI/LuaUI.cpp
	src/Engine/UI/LuaUI.hpp
	src/Engine/UI/TGUILua.cpp
	src/Engine/UI/TGUILua.hpp
	src/Engine/UI/UI.cpp
	src/Engine/UI/UI.hpp
	src/Engine/Utils.cpp
	src/Engine/Utils.hpp
)
add_library(MixRTS_Core SHARED ${MIXRTS_CORE_SOURCES})
target_link_libraries(
	MixRTS_Core
	SFML::Graphics
	SFML::Audio
	SFML::Network
	TGUI::TGUI
	sol2::sol2
	${LUA_LIBRARIES}
	${EXTRA_LIBS}
)
target_compile_definitions(MixRTS_Core PRIVATE MYDLL_EXPORTS)
if (WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
	target_link_options(MixRTS_Core PRIVATE -Wl,--exclude-all-symbols)
endif ()

add_executable(
	MixRTS
	src/Game/main.cpp
	src/Game/Args.cpp
	src/Game/Args.hpp
	src/Game/Debug/Crash.cpp
	src/Game/Debug/Crash.hpp
	src/Game/Scenes/TitleScreen.cpp
	src/Game/Scenes/TitleScreen.hpp
	src/Game/Scenes/LoadingScene.cpp
	src/Game/Scenes/LoadingScene.hpp
	src/Game/Scenes/InGame.cpp
	src/Game/Scenes/InGame.hpp
	src/Game/Scenes/ReplayInGame.cpp
	src/Game/Scenes/ReplayInGame.hpp
	src/Game/UI/ColorPlaneWidget.cpp
	src/Game/UI/ColorPlaneWidget.hpp
	src/Game/UI/ColorSliderWidget.cpp
	src/Game/UI/ColorSliderWidget.hpp
	${EXTRA_SOURCES}
	src/Game/Scenes/NetworkInGame.cpp
	src/Game/Scenes/NetworkInGame.hpp
	src/Game/Scenes/SpectatorInGame.cpp
	src/Game/Scenes/SpectatorInGame.hpp
	src/Game/Scenes/SyncTestInGame.cpp
	src/Game/Scenes/SyncTestInGame.hpp
	src/Game/Scenes/ViewerInGame.cpp
	src/Game/Scenes/ViewerInGame.hpp
)
target_link_libraries(MixRTS MixRTS_Core)

if (NOT NO_TEST)
	# The engine again, but built with MOCK defined (the mocked Screen,
	# TextureManager, SoundManager and UI replace the real ones, see
	# src/Resources/Game.hpp). The mocks live in this library (and not in the
	# test executable) because Game itself needs them.
	add_library(
		MixRTS_Core_Mock SHARED

		${MIXRTS_CORE_SOURCES}

		src/Engine/Mock/MockedScreen.cpp
		src/Engine/Mock/MockedScreen.hpp
		src/Engine/Mock/MockedSoundManager.cpp
		src/Engine/Mock/MockedSoundManager.hpp
		src/Engine/Mock/MockedTextureManager.cpp
		src/Engine/Mock/MockedTextureManager.hpp
		src/Engine/Mock/MockedUI.cpp
		src/Engine/Mock/MockedUI.hpp
	)
	target_link_libraries(
		MixRTS_Core_Mock
		SFML::Graphics
		SFML::Audio
		SFML::Network
		TGUI::TGUI
		sol2::sol2
		${LUA_LIBRARIES}
		${EXTRA_LIBS}
	)
	target_compile_definitions(MixRTS_Core_Mock PRIVATE MYDLL_EXPORTS MOCK)
	if (WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
		target_link_options(MixRTS_Core_Mock PRIVATE -Wl,--exclude-all-symbols)
	endif ()

	add_executable(
		MixRTS-tests

		tests/GameFixture.hpp
		tests/GameFixture.cpp
		tests/SaveStateTests.cpp
		tests/DeployTests.cpp
		tests/CarryallTests.cpp
		tests/DebugToolsTests.cpp
		tests/MovementTests.cpp
		tests/TestHelpers.hpp
		tests/WeaponTests.cpp
		tests/AutoAttackTests.cpp
		tests/StealthTests.cpp
		tests/LobbyTests.cpp
		tests/RollbackTests.cpp
		tests/ReplayTests.cpp
		tests/GameNetTests.cpp
		tests/TransportTests.cpp
		tests/SpectatorTests.cpp
		tests/pathfinding/AStarTests.cpp
		tests/main.cpp
	)
	target_compile_definitions(MixRTS-tests PRIVATE MOCK)
	target_include_directories(MixRTS-tests PRIVATE tests)

	# Deliberately NOT using GTest::gtest_main: tests/main.cpp provides its own
	# main() so that --mode/--video/--size can be parsed from the command line
	# and forwarded to GameFixture::configure() before RUN_ALL_TESTS() (see
	# tests/main.cpp for the exact flags).
	target_link_libraries(
		MixRTS-tests
		MixRTS_Core_Mock
		GTest::gtest
	)

	if (WIN32)
		add_custom_command(
			TARGET MixRTS-tests POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E copy_if_different
			$<TARGET_FILE:cpptrace::cpptrace>
			$<TARGET_FILE_DIR:MixRTS-tests>
		)
	endif()

	# Deliberately NOT using gtest_discover_tests(): it needs to actually run the
	# freshly built test executable at build time to enumerate its tests, which
	# is unnecessarily fragile (e.g. when cross-compiling for Windows, the
	# resulting .exe would have to run - through Wine - as part of the Linux
	# build). A single ctest entry running the whole gtest binary is enough.
	# Tests load mods/fonts using paths relative to the repo root, so make sure
	# ctest runs the binary from there regardless of the build directory.
	add_test(NAME MixRTS-tests COMMAND MixRTS-tests WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
	add_custom_command(TARGET MixRTS-tests POST_BUILD COMMAND cmake -E copy_directory_if_different "${CMAKE_SOURCE_DIR}/assets" "${CMAKE_BINARY_DIR}/tests_env/assets")
endif ()

set(MODS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/mods")
file(GLOB MOD_PATHS RELATIVE "${MODS_DIR}" "${MODS_DIR}/*")
foreach(MOD_NAME ${MOD_PATHS})
	set(FULL_PATH "${MODS_DIR}/${MOD_NAME}")

	# Check if it is a directory and contains its own CMakeLists.txt
	if (IS_DIRECTORY "${FULL_PATH}" AND EXISTS "${FULL_PATH}/CMakeLists.txt")
		message(STATUS "Adding mod: ${MOD_NAME}")
		set(MOD_DEST_PATH "${CMAKE_CURRENT_BINARY_DIR}/mods/${MOD_NAME}")
		set(TEST_MOD_DEST_PATH "${CMAKE_CURRENT_BINARY_DIR}/tests_env/mods/${MOD_NAME}")
		add_subdirectory("mods/${MOD_NAME}")
		add_dependencies(MixRTS "${MOD_NAME}")
		if (NOT NO_TEST)
			add_dependencies(MixRTS-tests "${MOD_NAME}_test")
		endif ()
	endif()
endforeach()

if (WIN32)
	add_custom_command(
		TARGET MixRTS POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_if_different
		$<TARGET_FILE:cpptrace::cpptrace>
		$<TARGET_FILE_DIR:MixRTS>
	)
endif()


set(ASSETS_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets")
message(STATUS "Scanning ${ASSETS_SOURCE_DIR}")
file(GLOB_RECURSE COMMON_ASSET_FILES CONFIGURE_DEPENDS
	"${ASSETS_SOURCE_DIR}/*.png"
	"${ASSETS_SOURCE_DIR}/*.ogg"
	"${ASSETS_SOURCE_DIR}/*.json"
	"${ASSETS_SOURCE_DIR}/*.gui"
	"${ASSETS_SOURCE_DIR}/*.ttf"
)

set(COPIED_FILES "")
message(STATUS "Install in ${CMAKE_CURRENT_BINARY_DIR}/assets")
foreach(COMMON_ASSET_PATH ${COMMON_ASSET_FILES})
	get_filename_component(FILE_NAME ${COMMON_ASSET_PATH} NAME)
	cmake_path(RELATIVE_PATH COMMON_ASSET_PATH BASE_DIRECTORY ${ASSETS_SOURCE_DIR} OUTPUT_VARIABLE COMMON_ASSET_PATH_REL)

	add_custom_command(
		OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/assets/${COMMON_ASSET_PATH_REL}"
		COMMAND ${CMAKE_COMMAND} -E copy "${COMMON_ASSET_PATH}" "${CMAKE_CURRENT_BINARY_DIR}/assets/${COMMON_ASSET_PATH_REL}"
		DEPENDS "${COMMON_ASSET_PATH}"
		COMMENT "Copy Common:${COMMON_ASSET_PATH_REL}"
	)
	list(APPEND COPIED_FILES "${CMAKE_CURRENT_BINARY_DIR}/assets/${COMMON_ASSET_PATH_REL}")
endforeach()
add_custom_target(common_assets ALL DEPENDS ${COPIED_FILES})

add_dependencies(MixRTS common_assets)
if (NOT NO_TEST)
	add_dependencies(MixRTS-tests common_assets)
endif ()
