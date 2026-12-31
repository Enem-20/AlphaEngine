# Only SDKs with a listing mode provide this entry point. Never pass a list
# request to an older script that would start the full release instead.
cmake_minimum_required(VERSION 3.28)
set(ALPHA_RELEASE_LIST ON)
include("${CMAKE_CURRENT_LIST_DIR}/BuildReleases.cmake")
