#!/bin/sh
# See the LICENSE file at the top of the project tree for copyright
# and license details.
#
# Validate the JUnit XML emitted by Gradle or Android instrumentation.
set -eu

dir=${1:?JUnit report directory required}
shift
require_broker=false
require_unit=false
require_device=false
require_apps=false
for requirement in "$@"; do
	case "$requirement" in
	--require-saf-broker) require_broker=true ;;
	--require-unit-tests) require_unit=true ;;
	--require-device-tests) require_device=true ;;
	--require-applications) require_apps=true ;;
	*)
		echo "Unknown report requirement" >&2
		exit 1
		;;
	esac
done
broker_executed=false
unit_op_executed=false
unit_comment_executed=false
unit_settings_executed=false
unit_hosts_executed=false
unit_torrent_executed=false
device_manifest_executed=false
device_client_executed=false
device_settings_executed=false
device_shortcut_executed=false
device_data_dir_executed=false
executed=false
for report in "$dir"/TEST-*.xml; do
	if [ ! -f "$report" ]; then
		echo "Missing JUnit reports in $dir" >&2
		exit 1
	fi
	# Both writers expose suite counters and direct testcase children.
	# Read only structural elements; stderr and stdout can quote XML.
	valid=$(xmllint --nonet --xpath 'boolean(
      /*[self::testsuite or self::testsuites] and //testsuite
      and not(//testsuite[
        not(number(@tests) = count(testcase))
        or (@skipped and not(number(@skipped) = count(testcase/skipped)))
        or not(number(@failures) = 0 and number(@errors) = 0)])
      and not(/testsuites[
        not(number(@tests) = count(testsuite/testcase))
        or (@skipped and not(number(@skipped) = count(testsuite/testcase/skipped)))
        or not(number(@failures) = 0 and number(@errors) = 0)])
      and not(//failure or //error))' "$report")
	if [ "$valid" != true ]; then
		echo "Invalid suite counts or failed tests in $report" >&2
		exit 1
	fi
	ran=$(xmllint --nonet --xpath 'boolean(//testsuite/testcase[not(skipped)])' "$report")
	if [ "$ran" = true ]; then
		executed=true
	fi
	if [ "$require_broker" = true ]; then
		# The API 29 CI image must exercise the broker. Other devices
		# may skip these tests when the native restriction is unavailable.
		covered=$(xmllint --nonet --xpath 'boolean(//testsuite[
          @name="dev.uhden.i2pd.router.TorrentSafBrokerContractTest"
          and not(testcase/skipped)
          and testcase[@name="replacedControlCannotRetireTheBroker"]
          and testcase[@name="retireIsGenerationFencedAndRebindYieldsANewGeneration"]
          and testcase[@name="reboundBrokerAnswersTheWholeTypedSurface"]])' "$report")
		if [ "$covered" = true ]; then
			broker_executed=true
		fi
	fi
	if [ "$require_unit" = true ]; then
		covered=$(xmllint --nonet --xpath 'boolean(
          //testsuite[@name="dev.uhden.i2pd.router.RouterControlOpTest"
            and not(testcase/skipped)
            and testcase[@name="documentAndStorageOperandsAreClosed"]
            and testcase[@name="adminOperandsAreClosed"]
            and testcase[@name="reviewRevisionAndOperandBoundsStayCanonical"]])' "$report")
		if [ "$covered" = true ]; then
			unit_op_executed=true
		fi
		covered=$(xmllint --nonet --xpath 'boolean(
          //testsuite[@name="dev.uhden.i2pd.router.CommentPresentationTest"
            and not(testcase/skipped)
            and testcase[@name="newestAndOlderPagesExposeBothDirections"]
            and testcase[@name="staleEmptyPageCorrectsToLastRetainedPage"]
            and testcase[@name="displayedRangeIsClampedAndNeverExceedsTotal"]])' "$report")
		if [ "$covered" = true ]; then
			unit_comment_executed=true
		fi
		covered=$(xmllint --nonet --xpath 'boolean(
          //testsuite[@name="dev.uhden.i2pd.router.SettingsRestartTest"
            and not(testcase/skipped)
            and testcase[@name="switchAndListSavesNeedNoEditorToOfferRestart"]
            and testcase[@name="staleOrBackgroundViewsCannotConfirmRestart"]
            and testcase[@name="closingEditorDefersAndShowingDialogPreventsStacking"]])' "$report")
		if [ "$covered" = true ]; then
			unit_settings_executed=true
		fi
		covered=$(xmllint --nonet --xpath 'boolean(
          //testsuite[@name="dev.uhden.i2pd.router.HostsExportFilterTest"
            and not(testcase/skipped)
            and testcase[@name="buildsTheExistingWireCommandForEachScope"]
            and testcase[@name="rejectsUnboundedOrWhitespacePrefixes"]])' "$report")
		if [ "$covered" = true ]; then
			unit_hosts_executed=true
		fi
		covered=$(xmllint --nonet --xpath 'boolean(
          //testsuite[@name="dev.uhden.i2pd.router.TorrentInputPolicyTest"
            and not(testcase/skipped)
            and testcase[@name="pageNumbersMapToBoundedOffsets"]
            and testcase[@name="rejectsInvalidAndOutOfRangePageNumbers"]
            and testcase[@name="searchFilterTrimsAndEnforcesTheWireBound"]])' "$report")
		if [ "$covered" = true ]; then
			unit_torrent_executed=true
		fi
	fi
	if [ "$require_device" = true ]; then
		covered=$(xmllint --nonet --xpath 'boolean(
          //testsuite[@name="dev.uhden.i2pd.router.RouterComponentAuthorityTest"
            and not(testcase/skipped)
            and testcase[@name="exportedComponentsAreMinimalAndProcessScoped"]
            and testcase[@name="routerForegroundTypeMatchesTheApiFloor"]
            and testcase[@name="cleartextPlatformTrafficStaysDisabled"]
            and testcase[@name="applicationBackupAndSecurityStatusMatchTheManifest"]])' "$report")
		if [ "$covered" = true ]; then
			device_manifest_executed=true
		fi
		covered=$(xmllint --nonet --xpath 'boolean(
          //testsuite[@name="dev.uhden.i2pd.router.RouterControlClientDeviceTest"
            and not(testcase/skipped)
            and testcase[@name="binderFailureFailsPendingOnceAndFencesLaterRequests"]])' "$report")
		if [ "$covered" = true ]; then
			device_client_executed=true
		fi
		covered=$(xmllint --nonet --xpath 'boolean(
          //testsuite[@name="dev.uhden.i2pd.router.SettingsAppearanceTest"
            and not(testcase/skipped)
            and testcase[@name="logsClaimCaptureProtectionWhileVisible"]
            and testcase[@name="highContrastSwitchRecreatesActivityAndReachesDialogs"]
            and testcase[@name="oledContrastChoiceRecreatesActivityAndStylesDialogs"]])' "$report")
		if [ "$covered" = true ]; then
			device_settings_executed=true
		fi
		covered=$(xmllint --nonet --xpath 'boolean(
          //testsuite[@name="dev.uhden.i2pd.router.ShortcutIntentDeviceTest"
            and not(testcase/skipped)
            and testcase[@name="launcherShortcutActionsRouteToDestinations"]
            and testcase[@name="consumedShortcutActionIsNotReplayedAfterRecreationOrOnNewIntent"]
            and testcase[@name="pendingSetupDefersShortcutUntilCompletion"]])' "$report")
		if [ "$covered" = true ]; then
			device_shortcut_executed=true
		fi
		covered=$(xmllint --nonet --xpath 'boolean(
          //testsuite[@name="dev.uhden.i2pd.router.DataDirMigrationDeviceTest"
            and not(testcase/skipped)
            and testcase[@name="freshInternalSelectionAndLockUseIsolatedAppStorage"]
            and testcase[@name="legacyExternalMigrationPreservesKeysAndCleansUp"]
            and testcase[@name="cleanupPendingRetryFinishesWithoutKeyLoss"]
            and testcase[@name="boundedLimitsRejectOversizedAndDeepLegacyTrees"]
            and testcase[@name="unsafeTreesForeignOwnershipAndConflictsFailClosed"]
            and testcase[@name="statusStringsAndAboutFormattingMatchPolicyStates"]])' "$report")
		if [ "$covered" = true ]; then
			device_data_dir_executed=true
		fi
	fi
done
if [ "$require_broker" = true ] && [ "$broker_executed" != true ]; then
	echo "Missing executed SAF broker retirement and rebind coverage in $dir" >&2
	exit 1
fi
if [ "$require_unit" = true ] &&
	{ [ "$unit_op_executed" != true ] || [ "$unit_comment_executed" != true ] ||
		[ "$unit_settings_executed" != true ] || [ "$unit_hosts_executed" != true ] ||
		[ "$unit_torrent_executed" != true ]; }; then
	echo "Missing executed Android unit regression coverage in $dir" >&2
	exit 1
fi
if [ "$require_device" = true ] &&
	{ [ "$device_manifest_executed" != true ] || [ "$device_client_executed" != true ] ||
		[ "$device_settings_executed" != true ] || [ "$device_shortcut_executed" != true ] ||
		[ "$device_data_dir_executed" != true ]; }; then
	echo "Missing executed Android device coverage in $dir" >&2
	exit 1
fi
if [ "$executed" != true ]; then
	echo "No executed test cases in $dir" >&2
	exit 1
fi

# These are fixed suite and case identifiers from the full-client build.
# Neither unrelated successful tests nor a skipped case establish coverage.
require_application_cases() {
	suite=$1
	shift
	predicate="@name='dev.uhden.i2pd.router.$suite' and not(testcase/skipped)"
	for method in "$@"; do
		predicate="$predicate and testcase[@name='$method']"
	done
	for file in "$dir"/TEST-*.xml; do
		match=$(xmllint --nonet --xpath "boolean(//testsuite[$predicate])" "$file")
		if [ "$match" = true ]; then
			return 0
		fi
	done
	echo "Missing executed $suite regression cases in $dir" >&2
	exit 1
}

if [ "$require_apps" = true ]; then
	if [ "$require_unit" = false ] && [ "$require_device" = false ]; then
		echo "Select a unit or device report for application coverage" >&2
		exit 1
	fi
	if [ "$require_unit" = true ]; then
		require_application_cases AddressBookRefreshTest \
			refreshStaysActiveUntilBothReadsComplete
		require_application_cases SecurityStatusTest \
			hardenedReportSelectsOnlySafeLabels
		require_application_cases TorrentSafStorageTest \
			openSizeSeparatesDeclaredLengthFromObservedProviderSize
		require_application_cases ApplicationProfileTest \
			mailChoicesMatchBothListenersAndNativeManagement \
			customIrcRouteCannotRetireAnotherNetworkOrSendMail
		require_application_cases MailMessageTest \
			blindCopiesOnlyEnterTheEnvelopeAndAllAddressesAreDistinct \
			attachmentPreviewPreservesBytesAndCompleteCharacters
		require_application_cases MailProtocolTest \
			routeCheckedOnBothSidesOfConnectAndAgainstTheBorrowedGeneration \
			noPartialSubmissionAndNoReplayAfterData \
			scanAndReopenRequireTheSameRouteAccountOrdinalUidAndSize
		require_application_cases UiAppearanceTest overlappingPrivateViewsCannotClearAnotherClaim
		require_application_cases IrcWireTest \
			completeReplyBindsSelectionAndClearsInput \
			noPartialOrUnreviewedFrameReachesTheSocket \
			wireLimitsCountOctetsAndRejectBrokenCharacters
		require_application_cases IrcPresentationTest \
			commandEditorCannotEnableDirectMessagesOrCarryKeys \
			aRepeatedLabelCannotReviveAnOldEditor
	fi
	if [ "$require_device" = true ]; then
		require_application_cases MailDocumentTest \
			refusalNeverTruncatesOrRetriesAWrite stoppedViewCancelsAnInProgressOpen
		require_application_cases IrcIsolatedServiceTest oneIsolatedSessionPerBindingAndNoReplay
		require_application_cases IrcFragmentTest \
			resizeKeepsDraftButSelectionChangeClearsAllEditors \
			localSearchAndRejectedInputNeverReachTheTransport
	fi
fi
