cmake_minimum_required(VERSION 3.20)
project(SpareCamSource LANGUAGES CXX)

add_library(SpareCamSource SHARED
  dllmain.cpp
  FrameBuffer.cpp
  FrameBuffer.h
  MediaSource.cpp
  MediaSource.h
  SourceLog.cpp
  SourceLog.h
  VirtualCamera.cpp
  SpareCamSource.def
)

# Match DllImport("SpareCam.Source.dll") in the WPF host.
set_target_properties(SpareCamSource PROPERTIES OUTPUT_NAME "SpareCam.Source")

target_compile_features(SpareCamSource PRIVATE cxx_std_17)
target_compile_definitions(SpareCamSource PRIVATE UNICODE _UNICODE)
target_link_libraries(SpareCamSource PRIVATE
  mfplat
  mfuuid
  mfsensorgroup
  ole32
  oleaut32
  uuid
  advapi32
  shell32
  ksproxy
)

add_executable(SpareCamVCamSmoke VCamSmoke.cpp)
target_compile_features(SpareCamVCamSmoke PRIVATE cxx_std_17)
target_compile_definitions(SpareCamVCamSmoke PRIVATE UNICODE _UNICODE)
target_link_libraries(SpareCamVCamSmoke PRIVATE
  mfplat
  mfuuid
  mfsensorgroup
  ole32
  oleaut32
  uuid
)

add_executable(SpareCamVCamCaptureE2E VCamCaptureE2E.cpp)
target_compile_features(SpareCamVCamCaptureE2E PRIVATE cxx_std_17)
target_compile_definitions(SpareCamVCamCaptureE2E PRIVATE UNICODE _UNICODE)
target_link_libraries(SpareCamVCamCaptureE2E PRIVATE
  mf
  mfplat
  mfreadwrite
  mfuuid
  mfsensorgroup
  ole32
  oleaut32
  uuid
)

if(MSVC)
  target_compile_options(SpareCamSource PRIVATE /W3 /EHsc)
  target_compile_options(SpareCamVCamSmoke PRIVATE /W3 /EHsc)
  target_compile_options(SpareCamVCamCaptureE2E PRIVATE /W3 /EHsc)
endif()
