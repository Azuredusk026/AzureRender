package org.azure.thesislocal;

import android.app.Activity;
import android.os.Bundle;
import android.content.res.AssetManager;
import android.widget.TextView;
import java.io.File;
import java.nio.file.Files;
import java.nio.charset.StandardCharsets;

public final class Study extends Activity {
    private static native String execute(AssetManager assets, String root);
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        File root = getFilesDir();
        // The host supplies one job inside this application's private directory.
        if (!new File(root, "request").renameTo(new File(root, "running"))) {
            finish();
            return;
        }
        TextView label = new TextView(this);
        label.setText("AzureRender   /   DRLR\n\nOff-screen Vulkan measurement");
        label.setTextSize(18);
        label.setPadding(60, 130, 50, 40);
        setContentView(label);
        new Thread(() -> {
            String status;
            try {
                System.loadLibrary("study");
                status = execute(getAssets(), root.getAbsolutePath());
            } catch (Throwable t) { status = t.toString(); }
            try {
                Files.write(new File(root,"partial").toPath(),
                    (status + " " + android.os.Process.myPid()).getBytes(StandardCharsets.UTF_8));
                Files.move(new File(root,"partial").toPath(), new File(root,"complete").toPath());
            } catch (Exception ex) { android.util.Log.e("AzureStudy", ex.toString()); }
            runOnUiThread(this::finish);
        }, "ThesisStudy").start();
    }
}
