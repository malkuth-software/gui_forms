# Writes a brotli copy beside each named file of a web site, which the page
# asks for by its URL (web/paint/shell.js, page.json "compression": "br")
# and the server sends with the file's own type and Content-Encoding br
# (web/paint/.htaccess). The page itself is unchanged: the browser decodes
# the transfer before the program sees a byte. A copy is rewritten only when
# its file is newer. NODE is the emsdk's Node (GUI_FORMS_WEB_NODE, from
# cmake/emscripten.cmake), which runs web_brotli.js: quality 11, lgwin 24.
#   cmake -DSITE=<site> -DFILES=<file|file|...> -DNODE=<node> -P web_precompress.cmake
# A named file that is missing fails the build.
cmake_minimum_required(VERSION 3.25)
if(NOT DEFINED NODE OR NOT EXISTS "${NODE}")
    message(FATAL_ERROR "web_precompress: NODE (the emsdk's Node, GUI_FORMS_WEB_NODE) is not set or missing")
endif()
string(REPLACE "|" ";" FILES "${FILES}")
foreach(file IN LISTS FILES)
    set(source "${SITE}/${file}")
    set(copy "${SITE}/${file}.br")
    if(NOT EXISTS "${source}")
        message(FATAL_ERROR "web_precompress: ${source} is missing")
    endif()
    if(EXISTS "${copy}" AND NOT "${source}" IS_NEWER_THAN "${copy}")
        continue()
    endif()
    execute_process(COMMAND "${NODE}" "${CMAKE_CURRENT_LIST_DIR}/web_brotli.js" "${source}" "${copy}"
                    RESULT_VARIABLE written)
    if(NOT written EQUAL 0)
        message(FATAL_ERROR "web_precompress: brotli of ${source} failed (${written})")
    endif()
    # The gzip copy an earlier build wrote: no page asks for it now.
    file(REMOVE "${SITE}/${file}.gz")
endforeach()
