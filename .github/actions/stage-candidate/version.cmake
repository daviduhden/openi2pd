# See the LICENSE file at the top of the project tree for copyright and
# license details.

cmake_minimum_required(VERSION 3.24)
include(build/cmake_modules/Version.cmake)
set_version(libi2pd/version.h product)
file(WRITE "product-version.txt" "${product}\n")
