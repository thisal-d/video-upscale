add_executable(VideoUpscaleUI WIN32
  main.cpp
  local_server.cpp
  app.rc
)

target_link_libraries(VideoUpscaleUI PRIVATE
  vu_json
  ws2_32
  comdlg32
  ole32
  shell32
  dwmapi
)

target_compile_definitions(VideoUpscaleUI PRIVATE UNICODE _UNICODE NOMINMAX)

set(VU_WEBVIEW2_DLL "${VU_THIRD_PARTY_DIR}/webview2/WebView2Loader.dll")
if(EXISTS "${VU_WEBVIEW2_DLL}")
  add_custom_command(TARGET VideoUpscaleUI POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VU_WEBVIEW2_DLL}" $<TARGET_FILE_DIR:VideoUpscaleUI>
  )
endif()
