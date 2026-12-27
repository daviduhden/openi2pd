/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: I2PdQSTileService.
 *
 * Quick Settings tile that sends the same explicit start/stop service
 * intents as the UI, gated behind an unlock prompt on the lock screen,
 * and refreshes from the process-wide router flag when listening
 * starts.
 *
 * A command the system refuses is logged. The tile keeps the previous
 * state instead of showing an optimistic one.
 *
 */

package dev.uhden.i2pd.router;

import android.content.ComponentName;
import android.content.Context;
import android.service.quicksettings.Tile;
import android.service.quicksettings.TileService;
import android.util.Log;

import androidx.core.content.ContextCompat;

/*
 * Quick Settings tile.
 *
 * <p>The tile sends the same explicit start/stop commands as the UI. It
 * never creates daemon state itself, never touches native code and does
 * not need an Activity. A tile click is a user interaction, so starting
 * a foreground service from it is permitted on modern Android.</p>
 */
public class I2PdQSTileService extends TileService {
    private static final String TAG = "I2PdQSTileService";

    @Override
    public void onClick() {
        super.onClick();
        if (isLocked()) {
            // Keep router start/stop controls off the lock screen.
            unlockAndRun(this::toggleRouter);
            return;
        }
        toggleRouter();
    }

    private void toggleRouter() {
        boolean wasRunning = RouterService.isRouterRunning();
        boolean delivered =
                wasRunning ? RouterService.requestStop(this) : RouterService.requestStart(this);
        if (!delivered) {
            // Do not show a state the service never accepted (Android
            // 12+ background-start restrictions and Android 15
            // BOOT_COMPLETED limits can reject the command).
            Log.w(TAG, "unable to deliver router command from tile");
            updateTile(wasRunning);
            return;
        }
        // Optimistic UI; onStartListening() refreshes from the real
        // service state once the command has been applied.
        updateTile(!wasRunning);
    }

    @Override
    public void onStartListening() {
        super.onStartListening();
        updateTile(RouterService.isRouterRunning());
    }

    @Override
    public void onTileAdded() {
        super.onTileAdded();
        updateTile(RouterService.isRouterRunning());
    }

    /*
     * Ask the system to refresh the tile after a router state change.
     * The tile lives in the router process, but a panel that is already
     * open does not call onStartListening() again.
     */
    static void requestRefresh(Context context) {
        if (context == null) {
            return;
        }
        try {
            TileService.requestListeningState(
                    context, new ComponentName(context, I2PdQSTileService.class));
        } catch (RuntimeException ignored) {
            // A device without quick-settings support need not fail the
            // service transition.
        }
    }

    private void updateTile(boolean running) {
        Tile tile = getQsTile();
        if (tile == null) {
            return;
        }
        try {
            tile.setState(running ? Tile.STATE_ACTIVE : Tile.STATE_INACTIVE);
            Context localized = ContextCompat.getContextForLanguage(this);
            tile.setLabel(localized.getString(R.string.app_name));
            tile.setContentDescription(localized.getString(R.string.tile_state_format,
                    localized.getString(R.string.app_name),
                    localized.getString(
                            running ? R.string.value_running : R.string.value_stopped)));
            tile.updateTile();
        } catch (RuntimeException e) {
            Log.w(TAG, "unable to update tile", e);
        }
    }
}
