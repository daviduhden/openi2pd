/*
 * See the LICENSE file at the top of the project tree for copyright and
 * license details.
 *
 * openi2pd: RouterControlCodec.
 */

package dev.uhden.i2pd.router;

import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.DataOutputStream;
import java.io.IOException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;

/**
 * Version 1 record layout. No arbitrary objects or class loaders.
 *
 * <p>The snapshot encoder and decoder share one field order and enforce
 * the same 1 MiB reply cap; the decoder also rejects trailing bytes.
 * Encoded strings are untrusted display data until validated. Log
 * records are sent newest first, at most 1000 rows and one bounded
 * reply, then restored to ascending wire order on decode.</p>
 */
final class RouterControlCodec {
    private RouterControlCodec() {
    }

    static byte[] snapshot(RouterSnapshot value) throws IOException {
        if (value == null)
            throw new IOException();
        var bytes = new ByteArrayOutputStream();
        var out = new DataOutputStream(bytes);
        out.writeUTF(value.state().name());
        out.writeBoolean(value.nativeStarted());
        out.writeBoolean(value.online());
        out.writeUTF(value.routerStatus());
        out.writeInt(value.routerStatusCode());
        out.writeUTF(value.routerError());
        out.writeLong(value.uptimeSeconds());
        out.writeInt(value.peers());
        out.writeInt(value.routers());
        out.writeInt(value.inboundTunnels());
        out.writeInt(value.outboundTunnels());
        out.writeInt(value.transitTunnels());
        out.writeBoolean(value.reseeding());
        out.writeBoolean(value.ntcp2());
        out.writeBoolean(value.ssu2());
        out.writeLong(value.inRate());
        out.writeLong(value.outRate());
        out.writeLong(value.inRate15());
        out.writeLong(value.outRate15());
        out.writeLong(value.totalReceived());
        out.writeLong(value.totalSent());
        out.writeLong(value.totalTransit());
        if (value.addresses().size() > 256)
            throw new IOException();
        out.writeInt(value.addresses().size());
        for (AddressInfo item : value.addresses()) {
            out.writeUTF(item.transport());
            out.writeUTF(item.host());
            out.writeInt(item.port());
            out.writeBoolean(item.published());
        }
        ServiceStates services = value.services();
        out.writeBoolean(services.httpProxy());
        out.writeBoolean(services.socksProxy());
        out.writeBoolean(services.bob());
        out.writeBoolean(services.sam());
        out.writeBoolean(services.i2cp());
        out.writeLong(value.graceRemainingMillis());
        out.writeUTF(value.errorText());
        out.writeUTF(value.startResult());
        strings(out, value.ratePages());
        strings(out, value.metrics());
        out.writeInt(value.stalled());
        out.writeUTF(value.hybrid());
        out.writeInt(value.unresponsive());
        out.writeInt(value.memoryPressure());
        out.writeBoolean(value.concentrationWarning());
        out.writeUTF(value.events());
        out.writeUTF(value.reachability());
        out.writeUTF(value.dataDirStatus().name());
        out.writeUTF(value.dataDirPath());
        if (bytes.size() > RouterControlOp.MAX_BYTES)
            throw new IOException();
        return bytes.toByteArray();
    }

    static RouterSnapshot snapshot(byte[] bytes) throws IOException {
        var in = input(bytes);
        DaemonWrapper.State state;
        try {
            state = DaemonWrapper.State.valueOf(in.readUTF());
        } catch (IllegalArgumentException malformed) {
            throw new IOException("invalid snapshot state", malformed);
        }
        var result = new RouterSnapshot(state, in.readBoolean(), in.readBoolean(), in.readUTF(),
                in.readInt(), in.readUTF(), in.readLong(), in.readInt(), in.readInt(), in.readInt(),
                in.readInt(), in.readInt(), in.readBoolean(), in.readBoolean(), in.readBoolean(),
                in.readLong(), in.readLong(), in.readLong(), in.readLong(), in.readLong(),
                in.readLong(), in.readLong(), addresses(in),
                new ServiceStates(in.readBoolean(), in.readBoolean(), in.readBoolean(),
                        in.readBoolean(), in.readBoolean()),
                in.readLong(), in.readUTF(), in.readUTF(), strings(in, 5),
                strings(in, RouterSnapshot.METRIC_ROWS), in.readInt(), in.readUTF(), in.readInt(),
                in.readInt(), in.readBoolean(), in.readUTF(), in.readUTF(),
                dataDirStatus(in.readUTF()), in.readUTF());
        if (in.available() != 0)
            throw new IOException();
        return result;
    }

    private static DaemonWrapper.DataDirStatus dataDirStatus(String token) throws IOException {
        try {
            return DaemonWrapper.DataDirStatus.valueOf(token);
        } catch (IllegalArgumentException malformed) {
            throw new IOException("invalid data-directory status", malformed);
        }
    }

    private static DataInputStream input(byte[] bytes) throws IOException {
        if (bytes == null || bytes.length > RouterControlOp.MAX_BYTES)
            throw new IOException();
        return new DataInputStream(new ByteArrayInputStream(bytes));
    }

    private static void strings(DataOutputStream out, List<String> values) throws IOException {
        out.writeInt(values.size());
        for (String value : values)
            out.writeUTF(value);
    }

    private static int count(DataInputStream in, int bound) throws IOException {
        int count = in.readInt();
        if (count < 0 || count > bound)
            throw new IOException();
        return count;
    }

    private static List<String> strings(DataInputStream in, int bound) throws IOException {
        int count = count(in, bound);
        List<String> result = new ArrayList<>(count);
        for (int i = 0; i < count; ++i)
            result.add(in.readUTF());
        return result;
    }

    private static List<AddressInfo> addresses(DataInputStream in) throws IOException {
        int count = count(in, 256);
        List<AddressInfo> result = new ArrayList<>(count);
        for (int i = 0; i < count; ++i)
            result.add(new AddressInfo(in.readUTF(), in.readUTF(), in.readInt(), in.readBoolean()));
        return result;
    }

    /**
     * Keep complete newest rows within a single bounded delivery.
     *
     * <p>Rows are written newest-first and a row that would exceed
     * {@link RouterControlOp#MAX_BYTES} is omitted rather than split;
     * decode reverses the list back to chronological order.</p>
     */
    static byte[] logs(List<LogEntry> rows) throws IOException {
        if (rows == null)
            throw new IOException();
        var bytes = new ByteArrayOutputStream();
        var row = new ByteArrayOutputStream();
        var out = new DataOutputStream(row);
        for (int i = rows.size() - 1; i >= 0 && i >= rows.size() - 1000; --i) {
            LogEntry entry = rows.get(i);
            row.reset();
            out.writeLong(entry.sequence());
            out.writeLong(entry.timestampSeconds());
            out.writeUTF(entry.level());
            out.writeUTF(entry.message());
            if (row.size() > RouterControlOp.MAX_BYTES - bytes.size())
                break;
            row.writeTo(bytes);
        }
        return bytes.toByteArray();
    }

    static List<LogEntry> logs(byte[] bytes) throws IOException {
        var in = input(bytes);
        List<LogEntry> result = new ArrayList<>();
        while (in.available() > 0) {
            if (result.size() >= 1000)
                throw new IOException();
            result.add(new LogEntry(in.readLong(), in.readLong(), in.readUTF(), in.readUTF()));
        }
        Collections.reverse(result);
        return Collections.unmodifiableList(result);
    }
}
