# Writes a gzip copy beside each named file of a web site, which the page
# asks for by its URL (web/paint/shell.js, page.json "gzip") and the server
# sends with the file's own type and Content-Encoding gzip (web/paint/
# .htaccess). The page itself is unchanged: the browser decodes the transfer
# before the program sees a byte. A copy is rewritten only when its file is newer.
#   cmake -DSITE=<site> -DFILES=<file|file|...> -P web_precompress.cmake
# A named file that is missing fails the build.
cmake_minimum_required(VERSION 3.25)
string(REPLACE "|" ";" FILES "${FILES}")
foreach(file IN LISTS FILES)
    set(source "${SITE}/${file}")
    set(copy "${SITE}/${file}.gz")
    if(NOT EXISTS "${source}")
        message(FATAL_ERROR "web_precompress: ${source} is missing")
    endif()
    if(EXISTS "${copy}" AND NOT "${source}" IS_NEWER_THAN "${copy}")
        continue()
    endif()
    # The raw format compresses the one file with no archive around it: the
    # gzip stream a server sends as Content-Encoding gzip.
    file(ARCHIVE_CREATE OUTPUT "${copy}" PATHS "${source}" FORMAT raw COMPRESSION GZip COMPRESSION_LEVEL 9)
endforeach()
