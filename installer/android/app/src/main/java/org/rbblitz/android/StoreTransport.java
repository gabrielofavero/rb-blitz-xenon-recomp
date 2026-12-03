// SPDX-License-Identifier: GPL-2.0-only
package org.rbblitz.android;

import android.os.SystemClock;
import java.io.IOException;
import java.io.InputStream;
import java.net.URI;
import java.net.URLConnection;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import javax.net.ssl.HttpsURLConnection;

public final class StoreTransport {
    private StoreTransport() {}

    private static native boolean receiveHead(long context, int status, String[] headers);
    private static native boolean receiveData(long context, byte[] data, int size);

    public static String send(String url, byte[] payload, String[] headers, String agent,
                              int connectTimeout, int readTimeout, int totalTimeout, long context) {
        HttpsURLConnection connection = null;
        final long deadline = SystemClock.elapsedRealtime() + totalTimeout;
        try {
            URI uri = URI.create(url);
            if (!"https".equalsIgnoreCase(uri.getScheme()) || uri.getHost() == null
                    || uri.getUserInfo() != null) return "the transport only speaks HTTPS";
            URLConnection opened = uri.toURL().openConnection();
            if (!(opened instanceof HttpsURLConnection)) return "HTTPS connection unavailable";
            connection = (HttpsURLConnection) opened;
            connection.setInstanceFollowRedirects(false);
            connection.setConnectTimeout(Math.min(connectTimeout, totalTimeout));
            connection.setReadTimeout(Math.min(readTimeout, totalTimeout));
            connection.setRequestProperty("Accept-Encoding", "identity");
            if (!agent.isEmpty()) connection.setRequestProperty("User-Agent", agent);
            if (payload != null) connection.setRequestProperty("Content-Type", "application/x-www-form-urlencoded");
            for (int index = 0; index < headers.length; index += 2) {
                connection.setRequestProperty(headers[index], headers[index + 1]);
            }
            if (payload != null) {
                connection.setRequestMethod("POST");
                connection.setDoOutput(true);
                connection.setFixedLengthStreamingMode(payload.length);
                try (var output = connection.getOutputStream()) {
                    output.write(payload);
                }
            }
            int status = connection.getResponseCode();
            var fields = new ArrayList<String>();
            for (Map.Entry<String, List<String>> entry : connection.getHeaderFields().entrySet()) {
                if (entry.getKey() == null) continue;
                for (String field : entry.getValue()) {
                    fields.add(entry.getKey());
                    fields.add(field.trim());
                }
            }
            if (!receiveHead(context, status, fields.toArray(new String[0]))) return null;
            try (InputStream input = status >= 400 ? connection.getErrorStream() : connection.getInputStream()) {
                if (input == null) return null;
                byte[] buffer = new byte[65536];
                while (SystemClock.elapsedRealtime() < deadline) {
                    int bytes = input.read(buffer);
                    if (bytes < 0 || !receiveData(context, buffer, bytes)) return null;
                }
                return "Android HTTP deadline exceeded";
            }
        } catch (IOException | IllegalArgumentException failure) {
            return "Android HTTPS request failed (" + failure.getClass().getSimpleName() + ")";
        } finally {
            if (connection != null) connection.disconnect();
        }
    }
}
