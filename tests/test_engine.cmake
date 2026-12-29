# Run the shipping programs as subprocesses with a disposable script tree.
# The first window presents a synthetic section. A script thread yields to
# the host twice and requests a clean shutdown through the real native.
cmake_minimum_required(VERSION 3.21)
string(RANDOM LENGTH 12 suffix)
set(root "${CMAKE_CURRENT_BINARY_DIR}/Engine fixture ${suffix}")
if(EXISTS "${root}")
  message(FATAL_ERROR "Fixture directory already exists")
endif()
set(lang "${root}/SYSTEM/sCrIpTs/Lang/src")
set(game "${root}/SL/scripts/Fixture/src")
file(MAKE_DIRECTORY "${lang}" "${game}")
function(run)
  execute_process(COMMAND ${ARGV}
    WORKING_DIRECTORY "${root}" RESULT_VARIABLE status
    OUTPUT_VARIABLE out ERROR_VARIABLE err TIMEOUT 45)
  if(NOT status STREQUAL "0")
    message(FATAL_ERROR "${ARGV0} failed (${status})\n${out}\n${err}")
  endif()
  message(STATUS "${out}")
  set(output "${out}\n${err}" PARENT_SCOPE)
endfunction()

# The compiler resolves other source units from installed TUFA files.
file(WRITE "${lang}/Object.java" "public class Object { public native void finalize(); }")
file(WRITE "${lang}/String.java" "public class String { public native void finalize(); }")
file(WRITE "${game}/Garage.java" "public class Garage { public Garage() {} }")
file(WRITE "${game}/Player.java" "public class Player {}")
file(WRITE "${root}/SYSTEM/sCrIpTs/util/src/Config.java" "public class Config { public Config(int value) {} }")
file(WRITE "${root}/SYSTEM/sCrIpTs/io/src/Controller.java" "public class Controller {}")
run("${COMPILER}" "${root}" ".")
file(WRITE "${lang}/System.java" [=[
  public class System {
    public static native int buildNumber();
    public static native int gc();
    public static native void log(String message);
    public static native void exit();
  }
]=])
file(WRITE "${game}/GameLogic.java" [=[
  public class GameLogic {
    public static Garage actualState;
    public static Garage garage;
    public static Player player;
  }
]=])
run("${COMPILER}" "${root}" ".")
file(WRITE "${lang}/Thread.java" [=[
  public class Thread {
    public Thread() {}
    public native void start();
    public static native void sleep(float ms);
    public void run() {
      sleep(0.0);
      sleep(0.0);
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
run("${HOST}" --probe-gc --root "${root}")
if(NOT output MATCHES "allocation pressure OK")
  message(FATAL_ERROR "The GC probe did not complete")
endif()
if(WINDOW)
  run("${HOST}" --game --window --root "${root}")
  if(NOT output MATCHES "fixture thread resumed" OR
     NOT output MATCHES "game exit=0 frames=[0-9]+ section=java.game.Garage" OR
     output MATCHES "Init aborted|Init stopped")
    message(FATAL_ERROR "The synthetic section did not run\n${output}")
  endif()
endif()
file(REMOVE_RECURSE "${root}")
