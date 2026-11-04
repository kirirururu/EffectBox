add_subdirectory(QNodeFlow)

find_package(Qt6 COMPONENTS Core Gui Widgets REQUIRED)
set(CMAKE_AUTOMOC ON)

qt_add_executable(EffectBox
	GraphMirror.cpp
	EngineClient.cpp
	GraphEditor.cpp
	PluginListDialog.cpp
	GraphIODialog.cpp
	MainWindow.cpp
	main.cpp
)

set_target_properties(EffectBox PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

target_link_libraries(EffectBox PRIVATE
	EffectBoxCommon
	QNodeFlow
)

add_dependencies(EffectBox EffectBoxEngine)
