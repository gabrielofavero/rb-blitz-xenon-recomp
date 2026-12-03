package org.rbblitz.android;

import java.io.IOException;
import java.net.URL;

import javax.net.ssl.HttpsURLConnection;

final class HttpsTransfers {
    private HttpsTransfers() {}

    static HttpsURLConnection open(String address, String userAgent) throws IOException {
        URL current = new URL(address);
        for (int redirects = 0; redirects <= 5; ++redirects) {
            if (!"https".equals(current.getProtocol()) || current.getUserInfo() != null ||
                    current.getHost().isEmpty()) {
                throw new IOException("The Ultimate download requires HTTPS.");
            }
            HttpsURLConnection connection = (HttpsURLConnection) current.openConnection();
            boolean keep = false;
            try {
                connection.setConnectTimeout(20_000);
                connection.setReadTimeout(30_000);
                connection.setUseCaches(false);
                connection.setInstanceFollowRedirects(false);
                connection.setRequestProperty("User-Agent", userAgent);
                connection.setRequestProperty("Accept-Encoding", "identity");
                int response = connection.getResponseCode();
                if (response == 200) {
                    keep = true;
                    return connection;
                }
                if (response != 301 && response != 302 && response != 303 &&
                        response != 307 && response != 308) {
                    throw new IOException("The Ultimate download returned HTTP " + response + '.');
                }
                String location = connection.getHeaderField("Location");
                if (location == null || location.trim().isEmpty()) {
                    throw new IOException("The Ultimate download redirect is incomplete.");
                }
                current = new URL(current, location);
            } finally {
                if (!keep) connection.disconnect();
            }
        }
        throw new IOException("The Ultimate download redirected too many times.");
    }
}
