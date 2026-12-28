package com.openpdfstudio.android;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

/** One request over HTTPS: Qt brings no encryption for Android, the system has its own. */
final class Fetch {
    static final int LIMIT = 64 * 1024 * 1024;

    volatile String error = "";
    volatile int got;
    volatile int total;
    private volatile boolean stopped;
    private volatile HttpURLConnection connection;

    /** The answer, or null with the reason in error. A body makes it a POST. Names and values alternate in headers. */
    byte[] load(String url, String[] headers, byte[] body, int timeoutMs) {
        try {
            connection = (HttpURLConnection) new URL(url).openConnection();
            connection.setConnectTimeout(timeoutMs);
            connection.setReadTimeout(timeoutMs);
            for (int i = 0; i + 1 < headers.length; i += 2) connection.setRequestProperty(headers[i], headers[i + 1]);
            // Unpacked by itself otherwise, and the size to come is then unknown.
            connection.setRequestProperty("Accept-Encoding", "identity");
            if (body != null) {
                connection.setDoOutput(true);
                connection.setFixedLengthStreamingMode(body.length);
                try (OutputStream out = connection.getOutputStream()) {
                    out.write(body);
                }
            }
            int status = connection.getResponseCode();
            if (status != HttpURLConnection.HTTP_OK) throw new IOException("HTTP " + status);
            total = Math.max(0, connection.getContentLength());
            ByteArrayOutputStream data = new ByteArrayOutputStream(Math.min(total, LIMIT));
            byte[] part = new byte[64 * 1024];
            try (InputStream in = connection.getInputStream()) {
                for (int n; (n = in.read(part)) >= 0; got = data.size()) {
                    if (stopped) throw new IOException("Stopped");
                    if (data.size() + n > LIMIT) throw new IOException("Too large");
                    data.write(part, 0, n);
                }
            }
            return data.toByteArray();
        } catch (Exception e) {
            error = e.getMessage() == null ? e.getClass().getSimpleName() : e.getMessage();
            return null;
        } finally {
            if (connection != null) connection.disconnect();
        }
    }

    void stop() {
        stopped = true;
    }
}
