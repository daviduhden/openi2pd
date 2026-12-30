# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: compile-free view/session authority for Android dialogs.

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()
set(java "${PROJECT_ROOT}/android/app/src/main/java/dev/uhden/i2pd/router")
file(READ "${java}/UiDialogEpoch.java" epoch)
foreach(required IN ITEMS "MAX_DIALOGS = 8;" "Token current;"
    "token == current" "visible.size() >= MAX_DIALOGS" "current = null;"
    "visible.clear();" "close(previous);")
  string(FIND "${epoch}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Android dialog authority missing: ${required}")
  endif()
endforeach()
string(FIND "${epoch}" "void retireView()" begin)
string(SUBSTRING "${epoch}" ${begin} -1 retirement)
string(FIND "${retirement}" "current = null;" revoke)
string(FIND "${retirement}" "close(previous);" dismiss)
if(revoke LESS 0 OR dismiss LESS revoke)
  message(FATAL_ERROR "Dialog authority must retire before dismissal")
endif()
foreach(fragment IN ITEMS AddressBookFragment RuntimeAdminFragment SettingsFragment TorrentsFragment)
  file(READ "${java}/${fragment}.java" source)
  foreach(required IN ITEMS "UiDialogEpoch dialogs" "dialogs.openView();" "dialogs.retireView();")
    string(FIND "${source}" "${required}" found)
    if(found LESS 0)
      message(FATAL_ERROR "${fragment} must own and revoke its dialog view")
    endif()
  endforeach()
  string(FIND "${source}" "public void onDestroyView()" begin)
  string(SUBSTRING "${source}" ${begin} -1 teardown)
  string(FIND "${teardown}" "dialogs.retireView();" revoke)
  string(FIND "${teardown}" "super.onDestroyView();" parent)
  if(revoke LESS 0 OR parent LESS revoke)
    message(FATAL_ERROR "${fragment} must revoke before view teardown")
  endif()
endforeach()
file(READ "${java}/TorrentsFragment.java" torrent)
foreach(required IN ITEMS "extends MaterialAlertDialogBuilder"
    "viewToken = dialogs.token();" "selectedTunnel = tunnel;"
    "selectedName = currentTunnelName;" "selectedTunnel == tunnel"
    "selectedName.equals(currentTunnelName)" "if (ready())"
    "dialogs.nest(owner.viewToken, dialog::dismiss)" "dialogOwners.clear();")
  string(FIND "${torrent}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Torrent dialogs must retain captured authority: ${required}")
  endif()
endforeach()
if(torrent MATCHES "new MaterialAlertDialogBuilder")
  message(FATAL_ERROR "Torrent dialogs must use their owned builder")
endif()

# The detail lookup must identify its own snapshot. A matching pair of
# fields in the list response alone cannot authorize a returned picker.
file(READ "${PROJECT_ROOT}/daemon/TuiServerCommon.cpp" server)
string(FIND "${server}" "BuildTorrentDetail (uint32_t" detail_begin)
string(FIND "${server}" "BuildTorrentSession (uint32_t" detail_end)
if(detail_begin LESS 0 OR detail_end LESS_EQUAL detail_begin)
  message(FATAL_ERROR "Torrent detail response boundary missing")
endif()
math(EXPR detail_length "${detail_end} - ${detail_begin}")
string(SUBSTRING "${server}" ${detail_begin} ${detail_length} detail)
foreach(required IN ITEMS
    "AppendField (payload, \"torrent.tunnel.index\", tunnelIndex)"
    "AppendField (payload, \"torrent.tunnel.name\", snapshot->tunnelName)"
    "AppendField (payload, \"detail.listRevision\", snapshot->listRevision)"
    "AppendTorrentDetail (payload, *it,")
  string(FIND "${detail}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Torrent detail response lost its selected owner: ${required}")
  endif()
endforeach()

foreach(required IN ITEMS
    "case REANNOUNCE -> single(id, TorrentControl.Action.REANNOUNCE)"
    "model.beginPayloadPicker(target)" "var target = model.takePayloadPicker()"
    "target.inSession(tunnel, currentTunnelName)" "if (!target.matches(fields))"
    "model.selectPayloadTree(target, uri,")
  string(FIND "${torrent}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Torrent row action lost its original target: ${required}")
  endif()
endforeach()
if(torrent MATCHES "torrent_storage_(tunnel|hash)")
  message(FATAL_ERROR "Do not restore payload grant authority from a Bundle")
endif()
file(READ "${java}/RouterService.java" router)
file(READ "${java}/RouterControlOp.java" operations)
file(READ "${java}/TorrentControl.java" torrent_control)
if(NOT operations MATCHES "TREE[(]35,[ \t\r\n]*5[)]"
    OR NOT torrent_control MATCHES "Long[.]toString[(]revision[)][.]equals[(]fields[.]get[(]\"detail[.]listRevision\"[)][)]")
  message(FATAL_ERROR "The picker must retain and compare its original list revision across Binder")
endif()
string(FIND "${router}" "public void selectPayloadTree(" select_begin)
string(FIND "${router}" "public void detachPayload(" select_end)
if(select_begin LESS 0 OR select_end LESS_EQUAL select_begin)
  message(FATAL_ERROR "Payload selection service boundary missing")
endif()
math(EXPR select_length "${select_end} - ${select_begin}")
string(SUBSTRING "${router}" ${select_begin} ${select_length} selection)
string(FIND "${selection}" "!target.confirm(" confirm)
string(FIND "${selection}" "I2PD_JNI::torrentCommand" lookup)
string(FIND "${selection}" "!I2PD_JNI.prepareSafMappingChange(ticket, target.tunnel()," prepare)
string(FIND "${selection}" "TorrentSafStorage.select(" take)
string(FIND "${selection}" "return changePayloadMapping(" reserve)
string(FIND "${selection}" "torrentInFlight.set(false)" release)
if(reserve LESS 0 OR confirm LESS reserve OR lookup LESS confirm OR prepare LESS lookup
    OR take LESS prepare OR release LESS take
    OR NOT selection MATCHES "Integer[.]parseInt[(]target[.]id[(][)][)], target[.]revision[(][)][)]"
    OR NOT selection MATCHES "target[.]name[(][)], target[.]hash[(][)], tree")
  message(FATAL_ERROR "Reserve, recheck and commit the original payload key before releasing the slot")
endif()
if(torrent MATCHES "detachStorage[(]|model[.]detachPayload[(]")
  message(FATAL_ERROR "Retire grants in the disk job, independently of fragment lifetime")
endif()

# Activity confirmations carry foreground/session authority.
file(READ "${java}/UiTransientDialogs.java" transient)
string(REGEX REPLACE "[ \t\r\n]+" "" transient_compact "${transient}")
foreach(required IN ITEMS
    "voidonStop(@NonNullLifecycleOwnerowner){retire();}"
    "voidretire(){window=null;dialogs.retireView();}"
    "returncurrent(token)&&source==window&&window!=null&&window.isShowing();"
    "if(token==null||token!=pending.get(button))"
    "pending.put(button,null);update(button);returncurrent(token);")
  string(FIND "${transient_compact}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Transient dialog lost its session or button owner: ${required}")
  endif()
endforeach()
foreach(owner IN ITEMS LogsFragment NetworkFragment)
  file(READ "${java}/${owner}.java" source)
  if(NOT source MATCHES "new UiTransientDialogs[(]this, viewModel[)]"
      OR NOT source MATCHES "dialogs[.]owns[(]")
    message(FATAL_ERROR "${owner} must gate choices on the visible dialog")
  endif()
endforeach()
file(READ "${java}/UiConfirmationAuthority.java" confirmation)
file(READ "${java}/MainActivity.java" activity)

# A frame only acknowledges delivery. Check the original operation
# before showing a completed edit or dropping pending user input.
foreach(owner IN ITEMS LogsFragment NetworkFragment AboutFragment AddressBookFragment)
  file(READ "${java}/${owner}.java" source)
  if(NOT source MATCHES "AdminReply[.]read[(]" OR source MATCHES "contains[(][^\n]*result=")
    message(FATAL_ERROR "Unbound administrative receipt in ${owner}")
  endif()
endforeach()
file(READ "${java}/AddressBookFragment.java" address_book)
string(REGEX REPLACE "[ \t\r\n]+" "" address_compact "${address_book}")
foreach(required IN ITEMS
    "if(!dialogs.sameView(token))returnfalse;busy=false;if(maySubmitDialog(token))returntrue;"
    "if(!finishWrite(token))return;varreply=AdminReply.read(command,result);"
    "if(!finishWrite(token))return;varreply=AdminReply.read(request,result);"
    "if(!finishWrite(token))return;varreply=AdminReply.subscription(outcome);")
  string(FIND "${address_compact}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Address book reply lost its approving view or session: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS "TorrentControl.reply(command, response)"
    "TorrentControl.receipt(Integer.toString(result.tunnel()), result.response())"
    "TorrentControl.receipt(Integer.toString(selected.tunnel()), response)")
  string(FIND "${torrent}" "${required}" receipt)
  if(receipt LESS 0)
    message(FATAL_ERROR "Missing torrent session receipt: ${required}")
  endif()
endforeach()
file(READ "${java}/UiWindowLayout.java" window_layout)
string(REGEX REPLACE "[ \t\r\n]+" "" window_compact "${window_layout}")
foreach(required IN ITEMS "if(!folds.isEmpty()){folds.clear();layout();}"
    "if(observer!=this)return;" "fold.isSeparating()" "FoldingFeature.OcclusionType.FULL"
    "tracker.removeWindowLayoutInfoListener(current)")
  string(FIND "${window_compact}" "${required}" fold_contract)
  if(fold_contract LESS 0)
    message(FATAL_ERROR "Missing window scope: ${required}")
  endif()
endforeach()

# Only the consumed marker survives process death. The retained model
# owns the pending value across recreation and a new VIEW is a new request.
file(READ "${java}/RouterViewModel.java" android_model)
string(REGEX REPLACE "[ \t\r\n]+" "" activity_compact "${activity}")
foreach(required IN ITEMS
    "incomingTorrentHandled=savedInstanceState.getBoolean(STATE_INCOMING_HANDLED,true);"
    "if(!incomingTorrentHandled)consumeIncomingTorrent(getIntent());"
    "setIntent(intent);consumeIncomingTorrent(intent);"
    "voidconsumeIncomingTorrent(Intentintent){incomingTorrentHandled=true;"
    "if(!incoming.magnet()&&(intent.getFlags()&Intent.FLAG_GRANT_READ_URI_PERMISSION)==0)return;"
    "viewModel.queueIncomingTorrent(incoming);"
    "if(!setupMode&&!setupDecisionPending&&!setupDecisionDeferred)openTransfers();"
    "outState.putBoolean(STATE_INCOMING_HANDLED,incomingTorrentHandled);")
  string(FIND "${activity_compact}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Missing one-shot torrent intent handling: ${required}")
  endif()
endforeach()
string(REGEX MATCHALL "consumeIncomingTorrent[(]getIntent[(][)][)]" launch_calls "${activity_compact}")
list(LENGTH launch_calls launch_count)
string(FIND "${activity_compact}" "privatevoidrequestSetupDecision()" setup_decision)
string(SUBSTRING "${activity_compact}" 0 ${setup_decision} creation)
if(setup_decision LESS 0 OR creation MATCHES "peekIncomingTorrent[(][)]"
    OR NOT launch_count EQUAL 1 OR activity MATCHES "incoming_torrent_value"
    OR android_model MATCHES "incoming_torrent_value" OR torrent MATCHES "incoming_torrent_value"
    OR activity_compact MATCHES "outState[.]put(String|Parcelable|Serializable)[(][^;]*(incoming|Incoming|getIntent)")
  message(FATAL_ERROR "A launch intent must not be replayed or saved as a torrent payload")
endif()

# Activity and dialog windows require separate flags before display.
file(READ "${java}/UiAppearance.java" appearance)
string(REGEX REPLACE "[ \t\r\n]+" "" appearance_compact "${appearance}")
foreach(required IN ITEMS
    "if(protectedScreen(activity))activity.getWindow().addFlags(WindowManager.LayoutParams.FLAG_SECURE)"
    "if(protectedScreen(dialog.getContext())||secureHost(dialog.getContext()))java.util.Objects.requireNonNull(dialog.getWindow()).addFlags(WindowManager.LayoutParams.FLAG_SECURE)")
  string(FIND "${appearance_compact}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Missing screen capture policy: ${required}")
  endif()
endforeach()
string(FIND "${activity}" "UiAppearance.protect(this);" protect_activity)
string(FIND "${activity}" "setContentView(R.layout.activity_main)" inflate_activity)
if(protect_activity LESS 0 OR inflate_activity LESS protect_activity
    OR NOT activity_compact MATCHES "super[.]onResume[(][)];UiAppearance[.]protect[(]this[)];")
  message(FATAL_ERROR "Protect the activity before inflation and on resume")
endif()
foreach(owner IN ITEMS UiFactory TorrentsFragment AddressBookFragment RuntimeAdminFragment)
  file(READ "${java}/${owner}.java" window_source)
  string(REGEX REPLACE "[ \t\r\n]+" "" window_compact "${window_source}")
  if(NOT window_compact MATCHES "vardialog=(super|builder)[.]create[(][)];UiAppearance[.]protect[(]dialog[)];")
    message(FATAL_ERROR "${owner} must protect each dialog when creating its window")
  endif()
endforeach()
foreach(owner IN ITEMS MainActivity SettingsFragment DashboardFragment StatisticsFragment
    NetworkFragment LogsFragment AboutFragment)
  file(READ "${java}/${owner}.java" window_source)
  if(NOT window_source MATCHES "UiFactory[.]dialog[(]"
      OR window_source MATCHES "new[ \t\r\n]+(MaterialAlertDialogBuilder|AlertDialog[.]Builder)")
    message(FATAL_ERROR "${owner} must use the protected dialog factory")
  endif()
endforeach()
file(READ "${java}/MailFragment.java" mail)
file(READ "${java}/ApplicationTunnels.java" app_tunnels)
file(READ "${java}/ApplicationProfile.java" app_profile)
foreach(required IN ITEMS "new UiTransientDialogs(owner, model)"
    "UiAppearance.protect(dialog)"
    "dialogs.owns(token, progress)" "dialogs.owns(token, window)"
    "profile.offer(saved, listening)" "ApplicationRoute.ticket(ticket)"
    "model.tunnelAdmin(\"app-route\", profile.route().encode()"
    "model.tunnelAdmin(create ? \"save\" : \"retire\", item.encode()"
    "default -> R.string.admin_unknown")
  string(FIND "${app_tunnels}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Optional listener review must retain ${required}")
  endif()
endforeach()
if(NOT app_profile MATCHES "item[.]equals[(]recipe[(]item[.]id[(][)], item[.]revision[(][)][)][)]"
    OR NOT mail MATCHES "ApplicationTunnels[.]show[(]this, ApplicationTunnels[.]Profile[.]MAIL[)]")
  message(FATAL_ERROR "Application profiles require an exact saved recipe and a reachably wired review")
endif()
file(READ "${java}/IrcFragment.java" irc)
file(READ "${java}/UiAppearance.java" appearance)
if(NOT mail MATCHES "window[.]addFlags[(]WindowManager[.]LayoutParams[.]FLAG_SECURE[)]"
    OR NOT appearance MATCHES "views[.]mayClear[(]protectedScreen[(]activity[)][)]")
  message(FATAL_ERROR "Private dialogs and overlapping fragments must preserve activity protection")
endif()
foreach(owner IN ITEMS mail irc)
  if(NOT "${${owner}}" MATCHES "UiAppearance[.]acquirePrivate[(]"
      OR NOT "${${owner}}" MATCHES "UiAppearance[.]releasePrivate[(]")
    message(FATAL_ERROR "Missing private view ownership in ${owner}")
  endif()
endforeach()

foreach(required IN ITEMS "Ticket current;" "ticket != current"
    "ticket.foreground != foreground" "ticket.session != session"
    "boolean consume(" "void sessionChanged()" "void stop()")
  string(FIND "${confirmation}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Activity confirmation authority missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS "confirmations.start();" "confirmations.stop();"
    "confirmations.sessionChanged();"
    "confirmations.register(dialog::dismiss)")
  string(FIND "${activity}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Activity confirmation lifecycle missing: ${required}")
  endif()
endforeach()
# A formatter may wrap after consume's opening parenthesis. Match only
# that call boundary; retain the captured ticket and admission operands.
function(has_confirmation_consumption text output)
  string(REGEX MATCH
    "if[ \t]*[(]!dialog[.]isShowing[(][)][)][ \t\r\n]*return;[ \t\r\n]*if[ \t]*[(]confirmations[.]consume[(][ \t\r\n]*ticket,[ \t\r\n]*confirmationReady[(][)][ \t]*&&[ \t]*admitted[.]getAsBoolean[(][)][)]"
    consumption "${text}")
  if(consumption)
    set(${output} TRUE PARENT_SCOPE)
  else()
    set(${output} FALSE PARENT_SCOPE)
  endif()
endfunction()
has_confirmation_consumption("${activity}" consumes_captured_ticket)
if(NOT consumes_captured_ticket)
  message(FATAL_ERROR "Activity confirmation must consume its captured ticket with current admission")
endif()
# Negative controls must change real source before checking refusal.
foreach(mutation IN ITEMS ticket visibility admission)
  if(mutation STREQUAL ticket)
    string(REPLACE "ticket, confirmationReady()" "otherTicket, confirmationReady()" candidate "${activity}")
  elseif(mutation STREQUAL visibility)
    string(REPLACE "!dialog.isShowing()" "false" candidate "${activity}")
  else()
    string(REPLACE "confirmationReady() && admitted.getAsBoolean()" "true" candidate "${activity}")
  endif()
  if(candidate STREQUAL activity)
    message(FATAL_ERROR "Confirmation authority mutation did not change its input: ${mutation}")
  endif()
  has_confirmation_consumption("${candidate}" accepts_mutation)
  if(accepts_mutation)
    message(FATAL_ERROR "Confirmation authority accepted mutated ${mutation}")
  endif()
endforeach()
file(READ "${java}/SettingsFragment.java" settings)
if(settings MATCHES "bindAutostart[(]AutoStartController[.]isEnabled")
  message(FATAL_ERROR "Autostart marker must not be read synchronously on the UI thread")
endif()
file(GLOB bundled_tunnels
  "${PROJECT_ROOT}/android/app/src/main/assets/tunnels.d/*.conf")
if(NOT bundled_tunnels)
  message(FATAL_ERROR "Bundled tunnel examples are missing")
endif()
foreach(tunnel IN LISTS bundled_tunnels)
  file(READ "${tunnel}" tunnel_source)
  string(REPLACE "\n" ";" tunnel_lines "${tunnel_source}")
  foreach(line IN LISTS tunnel_lines)
    string(STRIP "${line}" stripped)
    string(SUBSTRING "${stripped}" 0 1 first_char)
    if(first_char STREQUAL "[")
      message(FATAL_ERROR "Bundled tunnel examples must stay commented out: ${tunnel}")
    endif()
  endforeach()
endforeach()
file(READ "${java}/SetupFragment.java" setup)
if(setup MATCHES "autoStart = AutoStartController[.]isEnabled")
  message(FATAL_ERROR "Setup autostart marker must not be read synchronously on the UI thread")
endif()
foreach(required IN ITEMS "AutoStartController.isEnabled(app)"
    "final int expected = ++autostartReadGeneration;"
    "expected != autostartReadGeneration"
    "AutoStartController.setEnabled(app, enabled, false)")
  string(FIND "${setup}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Setup autostart must stay off-thread and generation-fenced: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS "bindAutostart(false);" "refreshAutostart();"
    "boolean enabled = AutoStartController.isEnabled(markerContext)"
    "generation != autostartReadGeneration" "++autostartReadGeneration;"
    "boolean applied = AutoStartController.setEnabled(markerContext, enabledValue, false)")
  string(FIND "${settings}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Autostart settings must stay off-thread and generation-fenced: ${required}")
  endif()
endforeach()
foreach(test_path IN ITEMS
    "android/app/src/test/java/dev/uhden/i2pd/router/AdminReplyTest.java"
    "android/app/src/test/java/dev/uhden/i2pd/router/TorrentControlTest.java"
    "android/app/src/test/java/dev/uhden/i2pd/router/UiPanesTest.java"
    "android/app/src/test/java/dev/uhden/i2pd/router/UiConfirmationAuthorityTest.java"
    "android/app/src/androidTest/java/dev/uhden/i2pd/router/MainActivityConfirmationTest.java"
    "android/app/src/androidTest/java/dev/uhden/i2pd/router/MainActivityNavigationTest.java"
    "android/app/src/androidTest/java/dev/uhden/i2pd/router/SettingsAppearanceTest.java")
  if(NOT EXISTS "${PROJECT_ROOT}/${test_path}")
    message(FATAL_ERROR "Missing Android activity regression: ${test_path}")
  endif()
endforeach()
