file(GLOB sci_sources CONFIGURE_DEPENDS scintilla/src/*.cxx scintilla/ScintillaEditBase/*.cpp)
add_library(scintilla STATIC ${sci_sources})
target_include_directories(scintilla PUBLIC scintilla/src scintilla/include scintilla/ScintillaEditBase)
target_include_directories(scintilla PRIVATE "${COMPAT_ROOT}/include/qt6/QtCore5Compat" "${COMPAT_ROOT}/include/qt6")
target_compile_definitions(scintilla PUBLIC SCINTILLA_QT=1 EXPORT_IMPORT_API=)
target_link_libraries(scintilla PUBLIC Qt6::Widgets PRIVATE "${COMPAT_ROOT}/lib/libQt6Core5Compat.dll.a")

add_library(tree_xml STATIC tree-sitter/src/lib.c tree-sitter-xml/xml/src/parser.c
    tree-sitter-xml/xml/src/scanner.c)
set_target_properties(tree_xml PROPERTIES AUTOMOC OFF AUTOUIC OFF)
target_include_directories(tree_xml PUBLIC tree-sitter/include PRIVATE tree-sitter/src tree-sitter-xml/xml/src)
