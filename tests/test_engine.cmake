# Run the shipping programs as subprocesses with a disposable script tree.
# A script thread yields to the host twice and requests a clean shutdown
# through the real native. The display-dependent run is optional.
cmake_minimum_required(VERSION 3.21)

# Installed as check_engine.cmake beside the programs. Never search PATH
# for a different build of the host or compiler. Only the installed test
# needs discovery, CTest already passes the targets for its configuration.
if(NOT DEFINED HOST AND NOT DEFINED COMPILER)
  find_program(HOST slrr_host PATHS "${CMAKE_CURRENT_LIST_DIR}" NO_DEFAULT_PATH REQUIRED)
  find_program(COMPILER compile_game_sources PATHS "${CMAKE_CURRENT_LIST_DIR}" NO_DEFAULT_PATH REQUIRED)
  find_package(Python3 QUIET COMPONENTS Interpreter)
  if(Python3_Interpreter_FOUND)
    set(PYTHON "${Python3_EXECUTABLE}")
    set(PREPARE "${CMAKE_CURRENT_LIST_DIR}/prepare_game.py")
  endif()
endif()
set(ENV{SDL_AUDIO_DRIVER} dummy)
set(ENV{SLRR_PIPELINE_CACHE} 0)
set(ENV{SLRR_NO_DIALOGS} 1)
string(RANDOM LENGTH 12 suffix)
set(root "${CMAKE_CURRENT_BINARY_DIR}/Engine fixture Ω 車 ${suffix}")
if(EXISTS "${root}")
  message(FATAL_ERROR "Fixture directory already exists")
endif()
set(lang "${root}/SYSTEM/sCrIpTs/Lang/src")
set(game "${root}/SL/scripts/Fixture/src")
file(MAKE_DIRECTORY "${lang}" "${game}" "${root}/SaVe/Driver.01")
function(run)
  execute_process(COMMAND ${ARGV}
    WORKING_DIRECTORY "${root}" RESULT_VARIABLE status
    OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 45)
  if(NOT status STREQUAL "0")
    message(FATAL_ERROR "${ARGV0} failed (${status})\n${out}\n${err}")
  endif()
  message(VERBOSE "${out}")
  set(output "${out}\n${err}" PARENT_SCOPE)
endfunction()

# The compiler resolves other source units from installed TUFA files.
file(WRITE "${lang}/Object.java" "public class Object { public Object() {} public native void finalize(); public native void wait(); }")
file(WRITE "${lang}/String.java" "public class String { public native void finalize(); }")
file(WRITE "${game}/Garage.java" "public class Garage { public Garage() {} }")
file(WRITE "${game}/Player.java" "import java.lang.*; public class Player { public String name; }")
file(WRITE "${root}/SYSTEM/sCrIpTs/util/src/Config.java" "public class Config { public Config(int value) {} }")
file(WRITE "${root}/SYSTEM/sCrIpTs/io/src/Controller.java" "public class Controller {}")
file(WRITE "${root}/SYSTEM/sCrIpTs/io/src/Input.java" "public class Input {}")
file(WRITE "${root}/SYSTEM/sCrIpTs/render/src/Frontend.java" "public class Frontend {}")
file(WRITE "${root}/SYSTEM/sCrIpTs/render/src/LoadingScreen.java" "public class LoadingScreen {}")
file(WRITE "${root}/SYSTEM/sCrIpTs/util/resource/src/GameRef.java" "public class GameRef {}")
file(WRITE "${root}/SYSTEM/sCrIpTs/util/resource/src/ResourceRef.java" "public class ResourceRef {}")
run("${COMPILER}" "${root}" ".")
file(WRITE "${lang}/System.java" [=[
  public class System {
    public static native int buildNumber();
    public static native int gc();
    public static native void arraycopy(Object src, int from, Object dst, int to, int count);
    public static native void log(String message);
    public static native void exit();
  }
]=])
file(WRITE "${root}/SYSTEM/sCrIpTs/io/src/File.java" [=[
  import java.lang.*;
  public class File {
    public String name;
    public File() {}
    public native int open(int mode);
    public native int write(int value);
    public native int write(float value);
    public native int write(String value);
    public native int readInt();
    public native float readFloat();
    public native String readString();
    public native void close();
  }
]=])
run("${COMPILER}" "${root}" ".")
file(WRITE "${game}/GameLogic.java" [=[
  import java.lang.*;
  public class GameLogic {
    public static Garage actualState;
    public static Garage garage;
    public static Player player;
    public static int gameMode;
    public static int carrerInProgress;
    public static int load(String directory) { return 0; }
    public static void loadDefaults() {
      player = new Player();
      player.name = "Player";
      gameMode = 1;
      System.log("fixture defaults loaded");
    }
  }
]=])
run("${COMPILER}" "${root}" ".")
file(WRITE "${lang}/GameType.java" [=[
  import java.util.resource.*;
  public class GameType extends Object {
    public native void setEventMask(int mask);
    public native void addTimer(float delay, int id);
    public GameType() {
      setEventMask(128);
      addTimer(0.0, 17);
    }
    public void handleEvent(GameRef source, int event, int id) {
      System.log("fixture timer dispatched");
      wait();
      System.log("fixture wait ended");
    }
  }
]=])
file(WRITE "${lang}/Thread.java" [=[
  import java.io.*;
  public class Thread {
    public Thread() {}
    public native void start();
    public static native void sleep(float ms);
    public void run() {
      sleep(0.0);
      sleep(0.0);
      File data;
      data = new File();
      data.name = "save/driver.01/session";
      if (data.open(0) == 1) {
        if (data.readInt() == 7221 && data.readFloat() == 12.5 && data.readFloat() == 1.0 &&
            data.readFloat() == 0.0 && data.readFloat() == 3.0)
          System.log(data.readString());
      } else {
        data.name = "SAVE\\DRIVER.01\\Session";
        data.open(1);
        data.write(7221);
        data.write(12.5);
        float[] ratios;
        ratios = new float[2];
        ratios[1] = 1;
        data.write(ratios[1]);
        int[] gears;
        gears = new int[1];
        gears[0] = 3;
        System.arraycopy(gears, 0, ratios, 3, 1);
        data.write(ratios[2]);
        data.write(ratios[3]);
        data.write("fixture save restored");
        System.log("fixture save created");
      }
      data.close();
      System.log("fixture thread resumed");
      System.exit();
    }
  }
]=])
run("${COMPILER}" "${root}" ".")
file(WRITE "${game}/Init.java" [=[
  import java.lang.*;
  public class Init {
    public Init(int value) {
      GameLogic.garage = new Garage();
      GameLogic.actualState = GameLogic.garage;
      Thread worker;
      worker = new Thread();
      worker.start();
    }
  }
]=])
run("${COMPILER}" "${root}" ".")
message(STATUS "Checking compiled scripts, garbage collection and headless startup")
run("${HOST}" --probe-gc --root "${root}")
if(NOT output MATCHES "allocation pressure OK")
  message(FATAL_ERROR "The GC probe did not complete")
endif()
function(test_boot)
  run("${HOST}" --game ${ARGV} --root "${root}")
  if(ARGV0 STREQUAL "--window")
    set(expected_backend "render=bgfx window=1")
  else()
    set(expected_backend "render=null window=0")
  endif()
  if(NOT output MATCHES "${expected_backend}" OR
     NOT output MATCHES "fixture thread resumed" OR
     NOT output MATCHES "game exit=0 frames=([3-9]|[1-9][0-9]+) section=java.game.Garage" OR
     output MATCHES "Init aborted|Init stopped|TREE fail|class not found")
    message(FATAL_ERROR "The synthetic section did not run\n${output}")
  endif()
  set(output "${output}" PARENT_SCOPE)
endfunction()
test_boot(--headless-frames 8)
if(NOT output MATCHES "fixture save created" OR NOT EXISTS "${root}/SaVe/Driver.01/Session")
  message(FATAL_ERROR "The first process did not create its save\n${output}")
endif()
test_boot(--headless-frames 8)
if(NOT output MATCHES "fixture save restored")
  message(FATAL_ERROR "A second process did not reload the save\n${output}")
endif()

# Compare the same synthetic compiler output and save across CI runners.
# Keep temporary directory names, timestamps and archive metadata out.
if(REPORT_FORMATS)
  file(GLOB_RECURSE classes RELATIVE "${root}" "${root}/*.class")
  list(SORT classes)
  list(LENGTH classes count)
  set(manifest "")
  foreach(class IN LISTS classes)
    file(SHA256 "${root}/${class}" digest)
    string(APPEND manifest "${class} ${digest}\n")
  endforeach()
  string(SHA256 compiled "${manifest}")
  file(SHA256 "${root}/SaVe/Driver.01/Session" saved)
  message(STATUS "Fixture classes (${count}) SHA256 ${compiled}")
  message(STATUS "Fixture save SHA256 ${saved}")
endif()

# Exercise the packaged setup command with a binary-only patch that moves
# a class. A later compileAll must not recreate its old copy.
if(PYTHON AND PREPARE)
  message(STATUS "Checking the setup helper and moved scripts")
  set(patch "${root}-patch")
  set(prepared "${root}-prepared")
  if(EXISTS "${patch}" OR EXISTS "${prepared}")
    message(FATAL_ERROR "Fixture directory already exists")
  endif()
  file(MAKE_DIRECTORY "${patch}/sl/Scripts/garage")
  file(COPY_FILE "${root}/SL/scripts/Fixture/Garage.class" "${patch}/sl/Scripts/garage/Garage.class")
  run("${PYTHON}" "${PREPARE}" "${root}" "${prepared}" --patch "${patch}")
  if(EXISTS "${prepared}/SL/scripts/Fixture/Garage.class" OR
     EXISTS "${prepared}/SL/scripts/Fixture/src/Garage.java" OR
     NOT EXISTS "${game}/Garage.java")
    message(FATAL_ERROR "The old class or its source was incorrectly staged")
  endif()
  run("${COMPILER}" "${prepared}" ".")
  run("${HOST}" --game --headless-frames 8 --root "${prepared}")
  if(NOT output MATCHES "fixture save restored" OR NOT output MATCHES "section=java.game.Garage")
    message(FATAL_ERROR "The prepared game failed to start\n${output}")
  endif()
  if(UNIX)
    # A launcher can supply just "slrr_host" in argv[0]. Restrict PATH to
    # this copy and launch from a directory with no game of its own.
    set(bin "${root}/launcher")
    set(work "${bin}/empty/work/dir")
    file(MAKE_DIRECTORY "${work}")
    file(CREATE_LINK "${HOST}" "${bin}/slrr_host" COPY_ON_ERROR)
    file(RENAME "${prepared}" "${bin}/game")
    function(test_launcher launcher)
      execute_process(COMMAND "${CMAKE_COMMAND}" -E env --unset=SLRR_GAME_ROOT
        "PATH=${bin}" "${launcher}" --game --headless-frames 8
        WORKING_DIRECTORY "${work}" RESULT_VARIABLE status
        OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 45)
      if(NOT status STREQUAL "0" OR NOT out MATCHES "fixture save restored")
        message(FATAL_ERROR "Could not find game beside ${launcher} (${status})\n${out}\n${err}")
      endif()
    endfunction()
    test_launcher(slrr_host)
    # A launcher may also be a link in its own game directory, with
    # the real executable in a read-only system location.
    set(link "${root}/linked")
    file(MAKE_DIRECTORY "${link}")
    file(CREATE_LINK "${bin}/slrr_host" "${link}/slrr_host" SYMBOLIC RESULT link_status)
    if(link_status STREQUAL "0")
      file(RENAME "${bin}/game" "${link}/game")
      test_launcher("${link}/slrr_host")
    endif()
    file(REMOVE_RECURSE "${link}" "${bin}")
  endif()
  file(REMOVE_RECURSE "${patch}" "${prepared}")
endif()

run("${HOST}" --game --headless-frames 1 --root "${root}")
if(NOT output MATCHES "render=null window=0" OR
   NOT output MATCHES "game exit=0 frames=1 section=java.game.Garage" OR
   output MATCHES "fixture thread resumed")
  message(FATAL_ERROR "Headless frame limit was not respected\n${output}")
endif()
if(WINDOW)
  message(STATUS "Checking windowed startup and shutdown")
  test_boot(--window)
endif()

function(expect_bench_failure code reason)
  execute_process(COMMAND "${HOST}" --game --root "${root}" ${ARGN}
    WORKING_DIRECTORY "${root}" RESULT_VARIABLE status
    OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 20)
  if(NOT status STREQUAL "${code}" OR NOT err MATCHES "${reason}" OR
     out MATCHES "drive done|game exit=0|TREE fail")
    message(FATAL_ERROR "Expected benchmark failure '${reason}' (${status})\n${out}\n${err}")
  endif()
  set(output "${out}" PARENT_SCOPE)
endfunction()

# A successful career load can leave the player without a car. The garage
# remains usable, but a direct map launch would bypass its driving checks.
test_boot(--headless-frames 8 --bench-career save/driver.01)
expect_bench_failure(12 "career has no active car" --headless-frames 8
  --bench-career save/driver.01 --bench-map Fixture)
if(output MATCHES "career loaded|fixture thread resumed")
  message(FATAL_ERROR "Carless career entered a driving benchmark\n${output}")
endif()
expect_bench_failure(13 "no map matches Absent" --headless-frames 8 --bench-map Absent --bench-drive 1)

# A bad recording must not silently turn into a full-throttle drive,
# even if the caller supplies a separate duration.
set(path "${root}/recorded drive.path")
set(identity "1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1")
set(header "# openslrr drive path v1\r\n")
expect_bench_failure(1 "requires a file name" --headless-frames 1 --replay-path)
expect_bench_failure(13 "cannot open" --headless-frames 1 --replay-path "${path}")
file(WRITE "${path}" "${header}0 ${identity}\r\n")
expect_bench_failure(13 "fewer than two samples" --headless-frames 1
  --replay-path "${path}" --bench-drive 2)
file(WRITE "${path}" "${header}-1 ${identity}\r\n0 ${identity}\r\n")
expect_bench_failure(13 "duration" --headless-frames 1 --replay-path "${path}")
file(WRITE "${path}" "${header}0 ${identity}\r\n1 ${identity}\r\n")
file(SHA256 "${path}" original)
expect_bench_failure(13 "same file" --headless-frames 1
  --record-path "./recorded drive.path" --replay-path "${path}")
file(SHA256 "${path}" after)
if(NOT original STREQUAL after)
  message(FATAL_ERROR "Recording over a replay changed its input")
endif()
# The CRLF recording is valid. The fixture has no car to finish it.
expect_bench_failure(13 "before the drive finished" --headless-frames 1 --replay-path "${path}")
if(NOT output MATCHES "2 samples, 1.0 s")
  message(FATAL_ERROR "Replay did not use the recorded duration\n${output}")
endif()
if(WINDOW)
  expect_bench_failure(13 "before the drive finished" --window --replay-path "${path}")
endif()
expect_bench_failure(13 "cannot write" --headless-frames 1 --record-path "${root}")
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND EXISTS "/dev/full")
  expect_bench_failure(13 "cannot write" --headless-frames 1 --record-path /dev/full)
endif()

# The menu section owns the dialog, but the dialog handles the button.
file(WRITE "${game}/MainMenu.java" [=[
  import java.lang.*;
  public class MainMenu extends Garage {
    public MainMenuDialog mmd;
    public MainMenu() { mmd = new MainMenuDialog(); }
  }
  public class MainMenuDialog {
    public void osdCommand(int command) {
      if (command == 59) System.log("fixture demo received");
    }
  }
]=])
run("${COMPILER}" "${root}" ".")
file(WRITE "${game}/Init.java" [=[
  public class Init {
    public Init(int value) {
      GameLogic.garage = new Garage();
      GameLogic.actualState = new MainMenu();
    }
  }
]=])
run("${COMPILER}" "${root}" ".")
run("${HOST}" --game --headless-frames 3 --auto-cmd demo --root "${root}")
string(REGEX MATCHALL "fixture demo received" demo_calls "${output}")
list(LENGTH demo_calls demo_count)
if(NOT demo_count EQUAL 1 OR output MATCHES "TREE fail|invoke miss java.game.MainMenu")
  message(FATAL_ERROR "Expected one demo command on the menu dialog\n${output}")
endif()

# Receiving the command is insufficient for a timed benchmark. Here the
# fixture stays on the menu until the frame limit ends the run.
expect_bench_failure(13 "before the drive finished" --headless-frames 1 --auto-cmd demo --bench-drive 1)
if(NOT output MATCHES "fixture demo received")
  message(FATAL_ERROR "Unfinished demo never received the command\n${output}")
endif()

# Startup shortcuts must work before modal input is available. A command
# received in the garage verifies the name survived the script defaults.
file(WRITE "${game}/Garage.java" [=[
  import java.lang.*;
  public class Garage {
    public Garage() {}
    public void osdCommand(int command) {
      if (command == 101 && GameLogic.carrerInProgress == 1)
        System.log(GameLogic.player.name);
    }
  }
]=])
run("${COMPILER}" "${root}" ".")
function(test_auto_new)
  run("${HOST}" --game --root "${root}" ${ARGV} --auto-cmd mainmenu FixtureDriver)
  if(NOT output MATCHES "fixture defaults loaded" OR NOT output MATCHES "FixtureDriver" OR
     NOT output MATCHES "game exit=0 frames=3 section=java.game.Garage" OR
     output MATCHES "TREE fail|Object.wait|FAIL auto-new")
    message(FATAL_ERROR "Automatic startup did not enter the garage\n${output}")
  endif()
endfunction()
test_auto_new(--headless-frames 3 --auto-new)
expect_bench_failure(12 "career has no active car" --headless-frames 3 --auto-new --bench-map Fixture)
if(WINDOW)
  test_auto_new(--no-wait)
endif()

# A timer can open a modal dialog inside a frame. There is no input in
# headless mode, so nested Object.wait() frames must share the same limit.
file(WRITE "${game}/Init.java" [=[
  import java.lang.*;
  public class Init {
    public static GameType timer;
    public Init(int value) {
      GameLogic.garage = new Garage();
      GameLogic.actualState = GameLogic.garage;
      timer = new GameType();
    }
  }
]=])
run("${COMPILER}" "${root}" ".")
execute_process(COMMAND "${HOST}" --game --headless-frames 2 --root "${root}"
  WORKING_DIRECTORY "${root}" RESULT_VARIABLE status
  OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 20)
if(NOT status STREQUAL "0" OR NOT out MATCHES "fixture timer dispatched" OR
   NOT out MATCHES "fixture wait ended" OR NOT out MATCHES "game exit=0 frames=2")
  message(FATAL_ERROR "Headless dialog failed (${status})
${out}
${err}")
endif()

# A duplicate class is a classpath error. An unattended run must not wait
# for a native error dialog.
file(MAKE_DIRECTORY "${root}/SL/scripts/Other")
file(COPY_FILE "${root}/SL/scripts/Fixture/Garage.class" "${root}/SL/scripts/Other/gArage.class")
execute_process(COMMAND "${HOST}" --game --headless-frames 1 --root "${root}"
  WORKING_DIRECTORY "${root}" RESULT_VARIABLE status
  OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 20)
if(NOT status STREQUAL "2" OR NOT err MATCHES "same script class")
  message(FATAL_ERROR "Duplicate class did not stop boot (${status})
${out}
${err}")
endif()
file(REMOVE "${root}/SL/scripts/Other/gArage.class")

# A valid System.class alone is insufficient to start a game. It used to
# enter the main loop with a blank window when the entry class was missing.
file(RENAME "${root}/SL/scripts/Fixture/Init.class" "${root}/Init.disabled")
execute_process(COMMAND "${HOST}" --game --headless-frames 1 --root "${root}"
  WORKING_DIRECTORY "${root}" RESULT_VARIABLE status
  OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 20)
if(NOT status STREQUAL "4" OR NOT err MATCHES "Init class missing" OR
    out MATCHES "after Init section|game exit=0")
  message(FATAL_ERROR "Missing Init did not stop boot (${status})\n${out}\n${err}")
endif()
file(REMOVE_RECURSE "${root}")
message(STATUS "Engine checks passed, including save creation and reload in a second process")
