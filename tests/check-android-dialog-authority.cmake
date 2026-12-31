# See the LICENSE file at the top of the project tree for copyright and
# license details.
#
# openi2pd: compile-free view/session authority for Android dialogs.

if(NOT PROJECT_ROOT)
  message(FATAL_ERROR "PROJECT_ROOT is required")
endif()
cmake_policy(PUSH)
cmake_policy(SET CMP0054 NEW)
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
foreach(required IN ITEMS
    "final DelayedCallbacks delayedCallbacks"
    "delayedCallbacks.postDelayed"
    "delayedCallbacks.cancelAll();")
  string(FIND "${torrent}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Torrent delayed callbacks must be retained and canceled: ${required}")
  endif()
endforeach()
string(REGEX MATCHALL "delayedCallbacks[.]cancelAll[(][)];" torrent_delayed_cancels "${torrent}")
list(LENGTH torrent_delayed_cancels torrent_delayed_cancel_count)
if(torrent_delayed_cancel_count LESS 2
    OR torrent MATCHES "status[.]postDelayed|label[.]postDelayed")
  message(FATAL_ERROR "Torrent delayed callbacks must be canceled on stop and view teardown")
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
foreach(required IN ITEMS
    "staticfinalclassRefreshTracker{"
    "if(blocked()||status==null||!refreshTracker.begin(2))return;"
    "if(refreshTracker.complete()&&status!=null)"
    "returnbusy||refreshTracker.active();"
    "dialogs.maySubmit(token,status!=null&&UiFactory.canPresent(this),blocked())")
  string(FIND "${address_compact}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Address book refresh must block mutations until both reads finish: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "HostsExportFilter.command("
    "hosts_scope_all"
    "hosts_prefix_invalid"
    "UiFactory.choiceGroup("
    "if (!dialog.isShowing() || !maySubmitDialog(")
  string(FIND "${address_book}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Address book export must use the structured wire filter: ${required}")
  endif()
endforeach()
foreach(owner IN ITEMS LogsFragment AddressBookFragment RuntimeAdminFragment)
  file(READ "${java}/${owner}.java" source)
  foreach(required IN ITEMS
      "UiAppearance.acquirePrivate(requireActivity(), this);"
      "UiAppearance.releasePrivate(requireActivity(), this);")
    string(FIND "${source}" "${required}" found)
    if(found LESS 0)
      message(FATAL_ERROR "${owner} must hold a paired private capture claim: ${required}")
    endif()
  endforeach()
endforeach()
file(READ "${java}/SettingsFragment.java" settings)
foreach(required IN ITEMS
    "SettingsRestart.canConfirm"
    "SettingsRestart.canOffer"
    "SettingsRestart.shouldDefer"
    "localNetworkPermission.launch(PERMISSION_ACCESS_LOCAL_NETWORK)"
    "pref_local_network_open_settings"
    "UiAppearance.protect(dialog);")
  string(FIND "${settings}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Settings restart or local-network recovery contract missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "TorrentInputPolicy.pageNumber("
    "TorrentInputPolicy.searchFilter("
    "UiFactory.setFieldError(")
  string(FIND "${torrent}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Torrent bounded input contract missing: ${required}")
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
file(READ "${java}/IrcClient.java" irc_client)
foreach(required IN ITEMS
    "new ThreadPoolExecutor.CallerRunsPolicy()"
    "static void closeLater(SocketChannel stream)"
    "closeLater(stream);")
  string(FIND "${irc_client}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "IRC close must never discard a channel release task: ${required}")
  endif()
endforeach()
if(irc_client MATCHES "DiscardPolicy")
  message(FATAL_ERROR "IRC close must not discard channel release tasks")
endif()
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
file(READ "${PROJECT_ROOT}/android/app/src/main/assets/tunnels.conf" android_tunnels_config)
foreach(required IN ITEMS
    "destination = irc.ilita.i2p"
    "#port = 6668"
    "#keys = irc-keys.dat"
    "destination = irc.postman.i2p"
    "#port = 6669"
    "#keys = irc-irc2p-keys.dat")
  string(FIND "${android_tunnels_config}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Android IRC tunnel example contract missing: ${required}")
  endif()
endforeach()
foreach(irc_example IN ITEMS IRC-Ilita.conf IRC-Irc2P.conf)
  file(READ "${PROJECT_ROOT}/android/app/src/main/assets/tunnels.d/${irc_example}" irc_source)
  if(irc_example STREQUAL "IRC-Ilita.conf")
    foreach(required IN ITEMS "destination = irc.ilita.i2p" "#port = 6668" "#keys = irc-keys.dat")
      string(FIND "${irc_source}" "${required}" found)
      if(found LESS 0)
        message(FATAL_ERROR "Android ${irc_example} missing: ${required}")
      endif()
    endforeach()
  else()
    foreach(required IN ITEMS "destination = irc.postman.i2p" "#port = 6669" "#keys = irc-irc2p-keys.dat")
      string(FIND "${irc_source}" "${required}" found)
      if(found LESS 0)
        message(FATAL_ERROR "Android ${irc_example} missing: ${required}")
      endif()
    endforeach()
    string(FIND "${irc_source}" "#keys = irc-keys.dat" reused_key)
    if(NOT reused_key LESS 0)
      message(FATAL_ERROR "Android ${irc_example} must not reuse the ILITA key file")
    endif()
  endif()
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
string(REGEX REPLACE "[ \t\r\n]+" "" setup_compact "${setup}")
foreach(required IN ITEMS
    "privatefinalRunnablecompletionAttempt=this::attemptPendingCompletion;"
    "mainHandler.removeCallbacks(completionAttempt);"
    "if(completeSetup())pendingCompletion=false;")
  string(FIND "${setup_compact}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Setup completion retry must stay lifecycle-safe and clear only on success: ${required}")
  endif()
endforeach()
string(REGEX REPLACE "[ \t\r\n]+" "" settings_compact "${settings}")
foreach(required IN ITEMS "bindAutostart(false);" "refreshAutostart();"
    "final int generation = ++autostartGeneration;"
    "final int expected = ++autostartReadGeneration;"
    "generation != autostartGeneration" "expected != autostartReadGeneration"
    "++autostartReadGeneration;")
  string(FIND "${settings}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Autostart settings must stay off-thread and generation-fenced: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "try{enabled=AutoStartController.isEnabled(markerContext);}catch(RuntimeExceptionunavailable){readable=false;}"
    "try{applied=AutoStartController.setEnabled(markerContext,enabledValue,false);}catch(RuntimeExceptionunavailable){applied=false;}"
    "preference.setEnabled(true);if(!result){Toast.makeText(requireContext(),R.string.pref_autostart_failed,Toast.LENGTH_SHORT).show();preference.setChecked(previous);return;}"
    "try{CONFIG_IO.execute(task);}catch(RuntimeExceptionunavailable){preference.setEnabled(true);preference.setChecked(previous);Toast.makeText(requireContext(),R.string.pref_autostart_failed,Toast.LENGTH_SHORT).show();returnfalse;}"
    "if(!success){if(current.isEnabled()){Toast.makeText(requireContext(),R.string.pref_autostart_read_failed,Toast.LENGTH_SHORT).show();}return;}"
    "try{CONFIG_IO.execute(task);}catch(RuntimeExceptionunavailable){if(!viewDestroyed&&isAdded()&&preference.isEnabled()){Toast.makeText(requireContext(),R.string.pref_autostart_read_failed,Toast.LENGTH_SHORT).show();}}")
  string(FIND "${settings_compact}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Autostart settings must recover from worker and executor failures: ${required}")
  endif()
endforeach()
string(FIND "${activity_compact}"
  "protectedvoidattachBaseContext(Contextbase){" attach_base_start)
if(attach_base_start LESS 0)
  message(FATAL_ERROR "MainActivity must define attachBaseContext")
endif()
string(SUBSTRING "${activity_compact}" ${attach_base_start} 512 attach_base_method)
string(FIND "${attach_base_method}"
  "AppCompatDelegate.setDefaultNightMode(nightMode(UiAppearance.read(base).theme()));super.attachBaseContext(base);"
  attach_base_order)
if(attach_base_order LESS 0)
  message(FATAL_ERROR
    "MainActivity must set the AppCompat night mode before attaching the base context")
endif()
if(attach_base_method MATCHES "getDelegate[(][)]")
  message(FATAL_ERROR
    "MainActivity must not obtain its AppCompat delegate before attaching the base context")
endif()
foreach(catalog IN ITEMS values values-es values-ru values-zh-rCN)
  file(READ "${PROJECT_ROOT}/android/app/src/main/res/${catalog}/strings.xml" android_catalog)
  foreach(required IN ITEMS "pref_autostart_failed" "pref_autostart_read_failed"
      "identity_qr_accessibility")
    string(FIND "${android_catalog}" "name=\"${required}\"" found)
    if(found LESS 0)
      message(FATAL_ERROR "Android ${catalog} missing localized feedback/accessibility string: ${required}")
    endif()
  endforeach()
endforeach()
file(READ "${java}/RuntimeAdminFragment.java" runtime_admin)
foreach(required IN ITEMS
    "static void applyQrAccessibility("
    "R.string.identity_qr_accessibility"
    "View.IMPORTANT_FOR_ACCESSIBILITY_YES"
    "applyQrAccessibility(qr, address);")
  string(FIND "${runtime_admin}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Runtime admin QR must carry a localized accessible description: ${required}")
  endif()
endforeach()
foreach(store_locale IN ITEMS en-US es-ES ru-RU zh-CN)
  foreach(store_file IN ITEMS title.txt short_description.txt full_description.txt)
    set(store_relative
      "android/fastlane/metadata/android/${store_locale}/${store_file}")
    if(NOT EXISTS "${PROJECT_ROOT}/${store_relative}")
      message(FATAL_ERROR "Missing Android store metadata: ${store_relative}")
    endif()
    file(READ "${PROJECT_ROOT}/${store_relative}" store_text)
    string(STRIP "${store_text}" store_trimmed)
    if(store_trimmed STREQUAL "")
      message(FATAL_ERROR "Empty Android store metadata: ${store_relative}")
    endif()
    if(store_file STREQUAL "title.txt" AND NOT store_trimmed STREQUAL "openi2pd")
      message(FATAL_ERROR "Android store title must stay the openi2pd brand: ${store_relative}")
    endif()
    if(NOT store_file STREQUAL "title.txt")
      string(FIND "${store_text}" "I2P" store_brand)
      if(store_brand LESS 0)
        message(FATAL_ERROR "Android store text must retain the I2P product term: ${store_relative}")
      endif()
    endif()
  endforeach()
endforeach()
foreach(test_path IN ITEMS
    "android/app/src/test/java/dev/uhden/i2pd/router/AdminReplyTest.java"
    "android/app/src/test/java/dev/uhden/i2pd/router/AddressBookRefreshTest.java"
    "android/app/src/test/java/dev/uhden/i2pd/router/TorrentControlTest.java"
    "android/app/src/test/java/dev/uhden/i2pd/router/UiPanesTest.java"
    "android/app/src/test/java/dev/uhden/i2pd/router/UiConfirmationAuthorityTest.java"
    "android/app/src/test/java/dev/uhden/i2pd/router/SecurityStatusTest.java"
    "android/app/src/test/java/dev/uhden/i2pd/router/TorrentSafStorageTest.java"
    "android/app/src/androidTest/java/dev/uhden/i2pd/router/MainActivityConfirmationTest.java"
    "android/app/src/androidTest/java/dev/uhden/i2pd/router/MainActivityNavigationTest.java"
    "android/app/src/androidTest/java/dev/uhden/i2pd/router/SettingsAppearanceTest.java")
  if(NOT EXISTS "${PROJECT_ROOT}/${test_path}")
    message(FATAL_ERROR "Missing Android activity regression: ${test_path}")
  endif()
endforeach()

# Installed-manifest privacy and isolation controls: no backup, no
# cleartext platform traffic, no extracted native libraries, isolated
# helpers and only the launcher plus permission-guarded exports.
file(READ "${PROJECT_ROOT}/android/app/src/main/AndroidManifest.xml" android_manifest)
foreach(required IN ITEMS
    "android:allowBackup=\"false\""
    "android:dataExtractionRules=\"@xml/data_extraction_rules\""
    "android:extractNativeLibs=\"false\""
    "android:fullBackupContent=\"@xml/backup_rules\""
    "android:networkSecurityConfig=\"@xml/network_security_config\""
    "android:usesCleartextTraffic=\"false\"")
  string(FIND "${android_manifest}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Android manifest lacks privacy hardening: ${required}")
  endif()
endforeach()
if(android_manifest MATCHES "android:debuggable=\"true\""
    OR android_manifest MATCHES "usesCleartextTraffic=\"true\"")
  message(FATAL_ERROR "Android manifest must not enable debugging or cleartext traffic")
endif()
foreach(service_rule IN ITEMS
    "IrcSessionService[^>]*isolatedProcess=\"true\"[^>]*exported=\"false\""
    "Su3VerifierService[^>]*isolatedProcess=\"true\"[^>]*exported=\"false\""
    "TorrentSafStorageService[^>]*exported=\"false\""
    "RouterService[^>]*exported=\"false\"")
  if(NOT android_manifest MATCHES "${service_rule}")
    message(FATAL_ERROR "Android service isolation/export contract changed: ${service_rule}")
  endif()
endforeach()
string(REGEX MATCHALL "android:exported=\"true\"" android_exports "${android_manifest}")
list(LENGTH android_exports android_export_count)
if(NOT android_export_count EQUAL 2)
  message(FATAL_ERROR "Only the launcher activity and permission-guarded tile may be exported")
endif()
if(android_manifest MATCHES "<activity-alias")
  message(FATAL_ERROR "Android manifest must not introduce exported activity aliases")
endif()
foreach(component_tag IN ITEMS activity service receiver provider)
  string(REGEX MATCHALL "<${component_tag}[ \t\r\n][^>]*>" component_blocks "${android_manifest}")
  foreach(block IN LISTS component_blocks)
    if(NOT block MATCHES "android:exported=\"true\"")
      continue()
    endif()
    if(component_tag STREQUAL "activity")
      if(NOT block MATCHES "android:name=\"[.]MainActivity\""
          OR block MATCHES "android:permission=")
        message(FATAL_ERROR "Only MainActivity without a permission may export an activity")
      endif()
    elseif(component_tag STREQUAL "service")
      if(NOT block MATCHES "android:name=\"[.]I2PdQSTileService\""
          OR NOT block MATCHES
              "android:permission=\"android[.]permission[.]BIND_QUICK_SETTINGS_TILE\"")
        message(FATAL_ERROR "Only the permission-guarded QS tile may export a service")
      endif()
    else()
      message(FATAL_ERROR "Android manifest must not export a ${component_tag}")
    endif()
  endforeach()
endforeach()

file(READ "${PROJECT_ROOT}/android/app/src/main/res/xml/network_security_config.xml"
    network_security_config)
string(REGEX REPLACE "[ \t\r\n]+" "" network_compact "${network_security_config}")
foreach(required IN ITEMS
    "<base-configcleartextTrafficPermitted=\"false\">"
    "<trust-anchors><certificatessrc=\"system\"/>"
    "</trust-anchors></base-config>")
  string(FIND "${network_compact}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Android network security config lacks ${required}")
  endif()
endforeach()
if(network_security_config MATCHES "src=\"user\"" OR network_security_config MATCHES "debug-overrides")
  message(FATAL_ERROR "Android network security config must not trust user anchors or debug overrides")
endif()
if(network_security_config MATCHES
    "cleartextTrafficPermitted[ \t\r\n]*=[ \t\r\n]*\"([Tt][Rr][Uu][Ee]|[^fF]|[fF][^aA]|[fF][aA][^lL]|[fF][aA][lL][^sS]|[fF][aA][lL][sS][^eE])[^\"]*\"")
  message(FATAL_ERROR "Android network security config must not permit cleartext traffic anywhere")
endif()

file(READ "${PROJECT_ROOT}/android/app/src/main/res/xml/backup_rules.xml" backup_rules)
string(REGEX REPLACE "[ \t\r\n]+" "" backup_compact "${backup_rules}")
foreach(domain IN ITEMS root file database sharedpref external
    device_root device_file device_database device_sharedpref)
  string(FIND "${backup_compact}" "<excludedomain=\"${domain}\"path=\".\"/>" found)
  if(found LESS 0)
    message(FATAL_ERROR "Android backup_rules.xml must exclude ${domain}")
  endif()
endforeach()

# Android 12+ separates cloud backup and device-to-device transfer into
# independently declared sections; both must exclude every domain.
file(READ "${PROJECT_ROOT}/android/app/src/main/res/xml/data_extraction_rules.xml"
    data_extraction_rules)
string(REGEX REPLACE "[ \t\r\n]+" "" extraction_compact "${data_extraction_rules}")
foreach(section IN ITEMS cloud-backup device-transfer)
  string(FIND "${extraction_compact}" "<${section}>" section_begin)
  string(FIND "${extraction_compact}" "</${section}>" section_end)
  if(section_begin LESS 0 OR section_end LESS_EQUAL section_begin)
    message(FATAL_ERROR "Android data_extraction_rules.xml lacks ${section}")
  endif()
  math(EXPR section_length "${section_end} - ${section_begin}")
  string(SUBSTRING "${extraction_compact}" ${section_begin} ${section_length} section_body)
  foreach(domain IN ITEMS root file database sharedpref external
      device_root device_file device_database device_sharedpref)
    string(FIND "${section_body}"
        "<excludedomain=\"${domain}\"path=\".\"/>" found)
    if(found LESS 0)
      message(FATAL_ERROR "Android ${section} must exclude ${domain}")
    endif()
  endforeach()
endforeach()

# The native process-role gate and seccomp sandbox must fail closed for
# the SAF broker and isolated SU3 verifier.
file(READ "${PROJECT_ROOT}/android/app/src/main/cpp/i2pd_android.cpp" android_jni)
foreach(required IN ITEMS
    "PR_SET_NO_NEW_PRIVS"
    "SECCOMP_SET_MODE_FILTER"
    "SECCOMP_FILTER_FLAG_TSYNC"
    "SECCOMP_RET_KILL"
    "__NR_ptrace"
    "__NR_process_vm_readv"
    "InstallAndroidProcessSandbox"
    "restrictSafStorageProcess"
    "initializeSu3Verifier")
  string(FIND "${android_jni}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Android native sandbox contract missing: ${required}")
  endif()
endforeach()
file(READ "${java}/Su3VerifierService.java" su3_service)
file(READ "${java}/IrcSessionService.java" irc_service)
foreach(required IN ITEMS "Process.myUid()" "Manifest.permission.INTERNET"
    "PackageManager.PERMISSION_DENIED")
  string(FIND "${su3_service}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "SU3 verifier must reject non-isolated network-capable processes: ${required}")
  endif()
  string(FIND "${irc_service}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "IRC helper must reject non-isolated network-capable processes: ${required}")
  endif()
endforeach()

# Notification actions stay immutable and private; no clipboard or
# WebView bridge may return to the Android UI.
string(REGEX REPLACE "[ \t\r\n]+" "" router_compact "${router}")
foreach(required IN ITEMS
    "PendingIntent.getService(this,1,newIntent(this,RouterService.class).setAction(ACTION_STOP),FLAG_IMMUTABLE|FLAG_UPDATE_CURRENT)"
    "PendingIntent.getService(this,draining?3:2,newIntent(this,RouterService.class).setAction(draining?ACTION_CANCEL_GRACEFUL_STOP:ACTION_GRACEFUL_STOP),FLAG_IMMUTABLE|FLAG_UPDATE_CURRENT)"
    "PendingIntent.getActivity(this,0,launch,FLAG_IMMUTABLE|FLAG_UPDATE_CURRENT)"
    ".setVisibility(NotificationCompat.VISIBILITY_PRIVATE)"
    ".setShowWhen(false)")
  string(FIND "${router_compact}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Android notification privacy contract missing: ${required}")
  endif()
endforeach()
if(router_compact MATCHES "FLAG_MUTABLE")
  message(FATAL_ERROR "Android PendingIntents must remain immutable")
endif()
file(GLOB_RECURSE android_java_sources
    "${PROJECT_ROOT}/android/app/src/main/java/*.java")
foreach(source IN LISTS android_java_sources)
  file(READ "${source}" source_text)
  if(source_text MATCHES "android[.]content[.]ClipboardManager"
      OR source_text MATCHES "android[.]webkit[.]WebView"
      OR source_text MATCHES "addJavascriptInterface[(]")
    message(FATAL_ERROR "Android source introduces clipboard or WebView authority: ${source}")
  endif()
endforeach()

# Read-only effective security status is rendered in About and localized.
file(READ "${java}/AboutFragment.java" about_fragment)
file(READ "${PROJECT_ROOT}/android/app/src/main/res/layout/fragment_about.xml" about_layout)
foreach(required IN ITEMS
    "R.id.text_security_status"
    "AndroidSecurityStatus.render(context)"
    "AndroidSecurityStatus.render(requireContext())")
  string(FIND "${about_fragment}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "About security status surface missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "android:id=\"@+id/text_security_status\""
    "android:accessibilityHeading=\"true\""
    "android:text=\"@string/about_security_label\"")
  string(FIND "${about_layout}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "About security status layout missing: ${required}")
  endif()
endforeach()
file(READ "${java}/SecurityStatus.java" security_status)
file(READ "${java}/AndroidSecurityStatus.java" android_security_status)
foreach(required IN ITEMS
    "record Snapshot("
    "about_security_processes_no_irc"
    "about_security_exports_unexpected"
    "about_security_capture_off")
  string(FIND "${security_status}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "SecurityStatus classification missing: ${required}")
  endif()
endforeach()
foreach(required IN ITEMS
    "ApplicationInfo.FLAG_ALLOW_BACKUP"
    "NetworkSecurityPolicy.getInstance()"
    "ServiceInfo.FLAG_ISOLATED_PROCESS"
    "ServiceInfo.FLAG_STOP_WITH_TASK"
    "android.permission.BIND_QUICK_SETTINGS_TILE"
    "UiAppearance.protectedScreen(app)"
    "base == PermissionInfo.PROTECTION_SIGNATURE"
    "base == PermissionInfo.PROTECTION_SIGNATURE_OR_SYSTEM")
  string(FIND "${android_security_status}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "AndroidSecurityStatus inspection missing: ${required}")
  endif()
endforeach()
string(FIND "${android_security_status}"
    "flags & PermissionInfo.PROTECTION_FLAG_PRIVILEGED" privileged_group)
if(NOT privileged_group LESS 0)
  message(FATAL_ERROR "Android exported-permission check must not treat PRIVILEGED as a strong base level")
endif()
foreach(catalog IN ITEMS values values-es values-ru values-zh-rCN)
  file(READ "${PROJECT_ROOT}/android/app/src/main/res/${catalog}/strings.xml" android_catalog)
  foreach(required IN ITEMS
      "about_security_label"
      "about_security_build_release"
      "about_security_build_debug"
      "about_security_backup_excluded"
      "about_security_backup_allowed"
      "about_security_cleartext_blocked"
      "about_security_cleartext_allowed"
      "about_security_exports_ok"
      "about_security_exports_unexpected"
      "about_security_processes_ok"
      "about_security_processes_no_irc"
      "about_security_processes_unexpected"
      "about_security_capture_on"
      "about_security_capture_off"
      "about_security_credentials")
    string(FIND "${android_catalog}" "name=\"${required}\"" found)
    if(found LESS 0)
      message(FATAL_ERROR "Android ${catalog} missing security status string: ${required}")
    endif()
  endforeach()
endforeach()
file(READ "${PROJECT_ROOT}/android/app/src/androidTest/java/dev/uhden/i2pd/router/RouterComponentAuthorityTest.java"
    component_authority)
foreach(required IN ITEMS
    "ServiceInfo.FLAG_ISOLATED_PROCESS"
    "ApplicationInfo.FLAG_ALLOW_BACKUP"
    "AndroidSecurityStatus.read(context)"
    "AndroidSecurityStatus.render(context)")
  string(FIND "${component_authority}" "${required}" found)
  if(found LESS 0)
    message(FATAL_ERROR "Android device manifest regression missing: ${required}")
  endif()
endforeach()
cmake_policy(POP)
