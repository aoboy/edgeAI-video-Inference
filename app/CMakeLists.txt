# person-guard Zephyr application.
#
# One app, two (three with the mock) detector backends. The backend is a
# Kconfig choice (PG_BACKEND_*); the matching detector source is compiled in
# here. Pure/portable files (labels, stats, preprocess, detector_mock) are also
# compiled unmodified by tests/host — keep them Zephyr-free.

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(person_guard LANGUAGES C CXX ASM)

# TFLM local static objects: Zephyr has no C++ ABI for thread-safe static
# init and TFLM doesn't need it (same flags the upstream TFLM samples use).
set(NO_THREADSAFE_STATICS -fno-threadsafe-statics)
zephyr_compile_options($<$<COMPILE_LANGUAGE:CXX>:${NO_THREADSAFE_STATICS}>)

# ---- portable core (no Zephyr APIs) ------------------------------------------
target_sources(app PRIVATE
  src/labels.c
  src/stats.c
  src/preprocess.c
)

# ---- Zephyr-side application --------------------------------------------------
target_sources(app PRIVATE
  src/main.c
  src/events.c
  src/pir.c
  src/buzzer.c
  src/detector_dispatch.c
)

# ---- camera: hardware DVP driver or synthetic frames --------------------------
if(CONFIG_PG_CAMERA_MOCK)
  target_sources(app PRIVATE src/camera_mock.c)
else()
  target_sources(app PRIVATE src/camera.c)
endif()

# ---- detector backend ----------------------------------------------------------
if(CONFIG_PG_BACKEND_TFLITE)
  target_sources(app PRIVATE src/detector_tflite.cpp)
elseif(CONFIG_PG_BACKEND_EXECUTORCH)
  target_sources(app PRIVATE src/detector_execu.cpp)
else()
  target_sources(app PRIVATE src/detector_mock.c)
endif()

# Embedded model blobs (produced by `make blob` -> tools/blobify.py).
if(CONFIG_PG_EMBED_MODEL)
  if(NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/generated/model_tflite.c
     AND NOT EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/generated/model_pte.c)
    message(FATAL_ERROR
      "PG_EMBED_MODEL is on but app/src/generated/ has no blobs.\n"
      "Run:  make models && make blob   (tools/download_models.sh + tools/blobify.py)")
  endif()
  target_sources_ifdef(CONFIG_PG_BACKEND_TFLITE app PRIVATE src/generated/model_tflite.c)
  target_sources_ifdef(CONFIG_PG_BACKEND_EXECUTORCH app PRIVATE src/generated/model_pte.c)
endif()

target_include_directories(app PRIVATE include)
