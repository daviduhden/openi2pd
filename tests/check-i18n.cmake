# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: check i18n.
#
# Compile-free check of native catalog registration, process-local
# language selection, TUI linkage and Android locale metadata. It never
# invokes a compiler, Gradle, CTest or a project binary.
#

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()

function(read_required path out_var)
  if(NOT EXISTS "${path}")
    message(FATAL_ERROR "Missing i18n file: ${path}")
  endif()
  file(READ "${path}" contents)
  set(${out_var} "${contents}" PARENT_SCOPE)
endfunction()

function(assert_present text needle description)
  string(FIND "${text}" "${needle}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "${description}: missing '${needle}'")
  endif()
endfunction()

function(assert_absent text needle description)
  string(FIND "${text}" "${needle}" position)
  if(NOT position EQUAL -1)
    message(FATAL_ERROR "${description}: found '${needle}'")
  endif()
endfunction()

set(top "${PROJECT_ROOT}/build/CMakeLists.txt")
set(i18n_cpp "${PROJECT_ROOT}/i18n/I18N.cpp")
set(langs "${PROJECT_ROOT}/i18n/I18N_langs.h")
set(english "${PROJECT_ROOT}/i18n/English.cpp")
set(spanish "${PROJECT_ROOT}/i18n/Spanish.cpp")
set(russian "${PROJECT_ROOT}/i18n/Russian.cpp")
set(chinese "${PROJECT_ROOT}/i18n/ChineseSimplified.cpp")
set(autoconf "${PROJECT_ROOT}/tools/autoconf_i2pd.cpp")
set(mail "${PROJECT_ROOT}/mail/main.cpp")
set(tui "${PROJECT_ROOT}/tui/main.cpp")
set(tui_client "${PROJECT_ROOT}/tui/ConsoleOptions.h")
set(android_gradle "${PROJECT_ROOT}/android/app/build.gradle")
set(locales "${PROJECT_ROOT}/android/app/src/main/res/xml/locales_config.xml")
set(android_guard "${PROJECT_ROOT}/android/tools/check-android-locales.pl")
set(language_policy "${PROJECT_ROOT}/docs/i18n.md")
set(readme "${PROJECT_ROOT}/README.md")
set(docs_index "${PROJECT_ROOT}/docs/index.md")
set(config_doc "${PROJECT_ROOT}/docs/user-guide/configuration.md")
set(sample_config "${PROJECT_ROOT}/contrib/i2pd.conf")

foreach(path IN ITEMS "${top}" "${i18n_cpp}" "${langs}" "${english}" "${spanish}"
    "${russian}" "${chinese}" "${autoconf}" "${mail}" "${tui}" "${tui_client}"
    "${android_gradle}" "${locales}" "${android_guard}" "${language_policy}"
    "${readme}" "${docs_index}" "${config_doc}" "${sample_config}")
  read_required("${path}" ignored)
endforeach()

read_required("${top}" cmake_text)
read_required("${i18n_cpp}" i18n_text)
read_required("${langs}" langs_text)
read_required("${english}" english_text)
read_required("${spanish}" spanish_text)
read_required("${russian}" russian_text)
read_required("${chinese}" chinese_text)
read_required("${autoconf}" autoconf_text)
read_required("${mail}" mail_text)
read_required("${tui}" tui_text)
if(tui_text MATCHES [=[SetStatus *[(] *"[^"]*" *[)]]=])
  message(FATAL_ERROR "Literal TUI status requires an explicit error flag")
endif()
read_required("${tui_client}" tui_client_text)
read_required("${android_gradle}" gradle_text)
read_required("${locales}" locales_text)
read_required("${android_guard}" guard_text)
read_required("${language_policy}" language_policy_text)
read_required("${readme}" readme_text)
read_required("${docs_index}" docs_index_text)
read_required("${config_doc}" config_doc_text)
read_required("${sample_config}" sample_config_text)

file(GLOB native_catalog_sources "${PROJECT_ROOT}/i18n/*.cpp")
foreach(catalog IN LISTS native_catalog_sources)
  get_filename_component(catalog_name "${catalog}" NAME)
  if(catalog_name STREQUAL "I18N.cpp")
    continue()
  endif()
  string(FIND "${cmake_text}" "${catalog_name}" catalog_registered)
  if(catalog_registered EQUAL -1)
    message(FATAL_ERROR "LANG_SOURCES does not register ${catalog_name}")
  endif()
endforeach()

assert_present("${english_text}" "English text is the canonical lookup key"
  "English source/fallback catalog")
assert_present("${langs_text}" "namespace spanish" "Spanish locale accessor")
assert_present("${langs_text}" "namespace russian" "Russian locale accessor")
assert_present("${langs_text}" "namespace chinese_simplified" "Chinese locale accessor")
assert_present("${i18n_text}" "EnvironmentLanguage" "locale environment fallback")
assert_present("${i18n_text}" "LC_NUMERIC" "numeric locale pinning")
assert_absent("${i18n_text}" "ClientContext.h" "I18N must not depend on the router client")
assert_present("${cmake_text}" "Threads::Threads \${I2PD_EXTRA_LIBS} libi2pdlang" "TUI catalog linkage")
assert_present("${tui_text}" "SetLanguage" "TUI language selection")
assert_present("${tui_text}" "i2p::i18n::tr" "TUI translation boundary")
# tr() returns std::string_view; C++23 has no operator+(std::string,
# string_view). Every concatenated translation must be materialised as
# std::string first.
if(tui_text MATCHES "[+][ \t\r\n]*i2p::i18n::tr")
  message(FATAL_ERROR "Materialize translated views across line breaks too")
endif()
assert_absent("${tui_text}" "+ i2p::i18n::tr (" "TUI translation concatenation must materialise std::string")
# Interactive autoconf prompts and result/error output belong to the
# shared catalogs, not raw std::cout/std::cerr literals. The wizard's
# ASK* operands are translated by the macros and harvested by the
# checker from those call sites.
assert_present("${autoconf_text}"
  [=[i2p::i18n::tr ("Language/Язык: ru, en, es, zh-Hans")]=]
  "autoconf language prompt translation")
assert_present("${autoconf_text}"
  [=[i2p::i18n::tr ("Save File: (\"i2pd_.conf\"):")]=]
  "autoconf save-file prompt translation")
assert_present("${autoconf_text}"
  [=[i2p::i18n::tr ("missing or unreadable file name")]=]
  "autoconf missing-file diagnostic translation")
assert_present("${autoconf_text}"
  [=[i2p::i18n::tr ("file name too long")]=]
  "autoconf overlong-name diagnostic translation")
assert_present("${autoconf_text}"
  [=[i2p::i18n::tr ("file name contains a NUL byte")]=]
  "autoconf NUL-name diagnostic translation")
assert_present("${autoconf_text}"
  [=[i2p::i18n::tr ("Cannot write configuration file: %s", outFileName.c_str ())]=]
  "autoconf write-failure diagnostic translation")
assert_present("${autoconf_text}" [=[answ == "sí"]=]
  "autoconf accepts the localized Spanish affirmative token")
assert_present("${autoconf_text}" [=[answ == "да"]=]
  "autoconf accepts the localized Russian affirmative token")
assert_absent("${autoconf_text}" [=[std::cout << "Save File]=]
  "autoconf save-file prompt must stay translated")
assert_absent("${autoconf_text}" [=[std::cerr << "missing or unreadable file name"]=]
  "autoconf missing-file error must stay translated")
assert_absent("${autoconf_text}" [=[std::cerr << "file name too long"]=]
  "autoconf overlong-name error must stay translated")
assert_absent("${autoconf_text}" [=[std::cerr << "file name contains a NUL byte"]=]
  "autoconf NUL-name error must stay translated")
assert_present("${mail_text}" [=[tr ("Mail accepted by server")]=]
  "optional mail client uses the shared catalog")

# The checker must harvest every interactive frontend, not only direct
# tr literals, and must keep command syntax verbatim in translations.
read_required("${PROJECT_ROOT}/i18n/check-i18n-catalogs.pl" native_guard)
assert_present("${native_guard}" "mail/main.cpp" "mail client harvest source")
assert_present("${native_guard}" "irc/main.cpp" "IRC client harvest source")
assert_present("${native_guard}" "ASKYN_MACRO" "autoconf macro harvest")
assert_present("${native_guard}" [=[ntr\s*\(]=] "plural source-key harvest")
assert_present("${native_guard}" "leading space mismatch" "leading separator check")
assert_present("${native_guard}" "trailing space mismatch" "trailing separator check")
assert_present("${native_guard}" "protected literal" "typed command/option literal check")
assert_present("${native_guard}" "control character" "terminal control character check")
assert_present("${spanish_text}" "Nivel de registro del daemon"
  "Spanish daemon log label keeps the daemon qualifier")
assert_present("${russian_text}" "Нет отменяемого пересева"
  "Russian reseed cancellation wording")
assert_present("${chinese_text}" "洪泛节点"
  "Chinese floodfill label")
assert_present("${chinese_text}" "没有可取消的重新播种任务"
  "Chinese reseed terminology stays consistent")
foreach(catalog_text IN ITEMS "${spanish_text}" "${russian_text}" "${chinese_text}")
  assert_present("${catalog_text}" "Cannot write configuration file: %s"
    "autoconf write-failure key present in every native catalog")
endforeach()

assert_present("${tui_client_text}" "--lang" "TUI language option")
assert_present("${gradle_text}" "localeFilters += [\"en\", \"es\", \"ru\", \"zh-rCN\"]"
  "Android locale filters")
assert_present("${locales_text}" "zh-CN" "Android Simplified Chinese locale")
assert_present("${guard_text}" "placeholder" "Android placeholder parity guard")
assert_absent("${guard_text}" "English-only" "legacy English-only guard")
assert_present("${guard_text}" "values-zh-rCN" "Simplified Chinese catalog check")
assert_present("${guard_text}" "'zh-CN' => [qw(other)]"
  "Chinese Android plural category")

# The four-language policy is documented once and linked from the entry
# pages.
foreach(tag IN ITEMS "en" "es" "ru" "zh-Hans" "zh-CN" "zh-TW" "zh-Hant")
  assert_present("${language_policy_text}" "${tag}" "language policy tag ${tag}")
endforeach()
assert_present("${readme_text}" "docs/i18n.md" "README language-policy link")
assert_present("${docs_index_text}" "i18n.md" "documentation index language-policy link")
assert_present("${config_doc_text}" "en, es, ru, zh-Hans" "configuration language table")
assert_present("${sample_config_text}" "docs/i18n.md" "sample configuration language reference")
assert_absent("${sample_config_text}" "built-in web/proxy" "removed web-console language wording")

# Localized confirmation hints must match the parser: the catalogs
# advertise [s/N] and [д/Н], so the TUI has to accept those letters as
# well.
assert_present("${spanish_text}" "[s/N]" "Spanish confirm hint")
assert_present("${russian_text}" "[д/Н]" "Russian confirm hint")
assert_present("${tui_text}" "IsAffirmative" "localized confirmation parser")
assert_present("${tui_text}" "answer == \"sí\"" "Spanish affirmative token")

# Status and prompt strings are translated at their boundary; rendering
# a prefixed status line through PutLine alone never matched a catalog
# key.
assert_present("${tui_text}" "void App::SetStatus (std::string message, bool error)"
  "SetStatus definition")
assert_present("${tui_text}" "std::string_view (message, N - 1)"
  "SetStatus source-literal lookup")
assert_present("${tui_text}" "std::string_view (label, N - 1)"
  "BeginPrompt source-literal lookup")
assert_present("${tui_text}" "App::BeginPrompt (PromptKind kind, std::string_view label"
  "translated prompt views must be accepted")
assert_present("${tui_text}" "m_PromptLabel.assign (label)"
  "retain an owned prompt after the translation expression")
assert_absent("${tui_text}" "i2p::i18n::tr (std::string_view (message))"
  "Runtime status values must not become catalog keys")
assert_absent("${tui_text}" "i2p::i18n::tr (std::string_view (label))"
  "Runtime prompt values must not become catalog keys")
assert_absent("${tui_text}" "i2p::i18n::tr (std::string_view (text))"
  "Rendered lines must preserve runtime data")
assert_present("${tui_text}" "SetLanguage (resolved->language)"
  "Resolved configuration must select the TUI language")
assert_absent("${tui_text}" "setlocale (LC_ALL"
  "Terminal encoding setup must not overwrite numeric locale pinning")
assert_present("${i18n_text}" "i2p::util::AtomicSharedPtr<const Selection>"
  "Concurrent readers retain one immutable locale selection")
assert_absent("${i18n_text}" "std::atomic<std::shared_ptr"
  "Locale publication must retain the libc++ capability fallback")
assert_present("${i18n_text}" "return ActiveSelection ()->tag;"
  "Language tag queries must resolve the initial environment")
assert_present("${cmake_text}" "target_link_libraries(libi2pdlang PUBLIC Threads::Threads)"
  "Standalone catalog consumers inherit the synchronization dependency")
assert_present("${tui_text}" "TorrentErrorText (info.error)"
  "Known torrent errors need a closed presentation mapping")
assert_present("${tui_text}" "WrapUtf8 (translated, width)"
  "Translated help must wrap before scroll bounds are calculated")

# Multibyte labels must use display columns, never byte length.
string(FIND "${tui_text}" "DisplayWidth (prefix)" detail_width)
if(detail_width EQUAL -1)
  message(FATAL_ERROR "BuildDetailGeneral sizes its wrap budget from byte length")
endif()
assert_present("${tui_text}" "TorrentStatusText" "localized torrent status rendering")

# Line endings are part of catalog hygiene: the Android/Xml and native
# catalog guards reject CRLF, and a Windows checkout with core.autocrlf
# would otherwise convert them and fail on an unmodified tree. The
# repository .gitattributes must pin LF for every localized format and
# keep only the Windows command script on CRLF.
set(gitattributes_path "${PROJECT_ROOT}/.gitattributes")
read_required("${gitattributes_path}" gitattributes_text)
assert_present("${gitattributes_text}" "* text=auto eol=lf"
  "line endings are pinned to LF on every platform")
assert_present("${gitattributes_text}" "/build/build_mingw.cmd text eol=crlf"
  "the Windows command script keeps CRLF")
foreach(binary_glob IN ITEMS "*.png binary" "*.ico binary" "*.jar binary")
  assert_present("${gitattributes_text}" "${binary_glob}"
    "binary assets are excluded from line-ending conversion (${binary_glob})")
endforeach()
assert_present("${guard_text}" "fail_encoding( 'CRLF line ending', \$path, \$line )"
  "Android CRLF diagnostic names the file and line")

# Full catalog contract: key/placeholder/plural parity, no translated
# identifiers and every tr()/SetStatus()/BeginPrompt() literal present.
# Source selection uses repository identities rather than native paths.
read_required("${PROJECT_ROOT}/i18n/check-i18n-catalogs.pl" native_guard)
assert_present("${native_guard}" "File::Spec->abs2rel( \$path, \$root )"
  "trusted-source selection derives repository-relative paths")
assert_present("${native_guard}" "File::Spec->splitdir("
  "trusted-source selection normalizes native separators")
read_required("${PROJECT_ROOT}/tools/tests/maintenance-checkers.t" native_fixtures)
assert_present("${native_fixtures}" "win32 terminal failure probe"
  "trusted-source regression covers the Windows terminal")
assert_present("${native_fixtures}"
  "rendered operands remain outside trusted label harvesting"
  "source harvesting must exclude rendered user data")
read_required("${PROJECT_ROOT}/tests/i18n-catalog-fixtures.t" i18n_fixtures)
assert_present("${i18n_fixtures}" "registry descriptions and keyboard hints"
  "native i18n fixtures distinguish labels from keyboard command tokens")
assert_present("${i18n_fixtures}" "autoconf ASK* macro literals"
  "native i18n fixtures cover wizard macro harvesting")
assert_present("${i18n_fixtures}" "plural lookup is keyed by the English plural operand"
  "native i18n fixtures cover ntr plural-key harvesting")
assert_present("${i18n_fixtures}" "ternary tr() labels require catalog entries"
  "native i18n fixtures cover ternary translation harvesting")
assert_present("${i18n_fixtures}" "typed command and option literals stay verbatim"
  "native i18n fixtures cover protected typed literals")
assert_present("${i18n_fixtures}" "terminal C1 control characters are rejected"
  "native i18n fixtures cover terminal control rejection")

# The interpreter is passed by the test definition (configure-time
# discovery); a run-time lookup made the contract depend on the ctest
# PATH and silently skipped it on Windows.
if(NOT PERL_EXECUTABLE)
  find_program(PERL_EXECUTABLE NAMES perl)
endif()
if(NOT PERL_EXECUTABLE)
  message(FATAL_ERROR
    "Perl is required for the native catalog contract; register the test "
    "without -DPERL_EXECUTABLE only when Perl is installed")
else()
  execute_process(
    COMMAND "${PERL_EXECUTABLE}" "${PROJECT_ROOT}/i18n/check-i18n-catalogs.pl"
      --root "${PROJECT_ROOT}"
    RESULT_VARIABLE catalog_result
    OUTPUT_VARIABLE catalog_output
    ERROR_VARIABLE catalog_error)
  if(NOT catalog_result EQUAL 0)
    message(FATAL_ERROR
      "i18n catalog check failed (${PERL_EXECUTABLE}, result ${catalog_result}):\n${catalog_output}${catalog_error}")
  endif()
endif()

message(STATUS "i18n-static: OK")

assert_present("${tui_text}" "App::PutLine (int row, std::string_view text,"
  "synchronous rendering accepts catalog views")
if(tui_text MATCHES [=[SetStatus \("[^"]*"\);]=])
  message(FATAL_ERROR "Every literal status needs an explicit severity")
endif()
foreach(metric IN ITEMS unresponsive stalled)
  assert_present("${tui_text}" "${metric} & (uint64_t { 1 } << i)"
    "The TUI must form the metric mask at its parsed width")
endforeach()
