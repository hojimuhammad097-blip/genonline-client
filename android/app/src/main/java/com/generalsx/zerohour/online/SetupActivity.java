package com.generalsx.zerohour.online;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.app.ProgressDialog;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.provider.Settings;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;

public class SetupActivity extends Activity {
    private static final int REQUEST_PICK_GAME = 1001;
    private static final int REQUEST_PICK_BASE = 1002;
    private static final int REQUEST_STORAGE = 1003;

    private String pendingMode;
    private boolean awaitingStorage;
    private boolean preparing;
    private TextView summary;
    private TextView paths;
    private Button playButton;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        DiagnosticLog.installUncaughtHandler();
        DiagnosticLog.log("SetupActivity.onCreate");

        int pad = dp(24);
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(0xFFF5F1E8);

        LinearLayout root = new LinearLayout(this);
        root.setOrientation(LinearLayout.VERTICAL);
        root.setPadding(pad, pad, pad, pad);
        scroll.addView(root);

        TextView title = new TextView(this);
        title.setText("Generals Online");
        title.setTextSize(30);
        title.setTextColor(0xFF172017);
        root.addView(title);

        TextView subtitle = new TextView(this);
        subtitle.setText("Zero Hour Android client");
        subtitle.setTextSize(15);
        subtitle.setTextColor(0xFF6B6045);
        subtitle.setPadding(0, dp(2), 0, dp(22));
        root.addView(subtitle);

        summary = new TextView(this);
        summary.setTextSize(17);
        summary.setTextColor(0xFF172017);
        root.addView(summary);

        paths = new TextView(this);
        paths.setTextSize(14);
        paths.setTextColor(0xFF3B443B);
        paths.setPadding(0, dp(12), 0, dp(18));
        root.addView(paths);

        Button pickGame = new Button(this);
        pickGame.setText("Select Zero Hour folder");
        pickGame.setOnClickListener(v -> beginPick("game"));
        root.addView(pickGame);

        Button pickBase = new Button(this);
        pickBase.setText("Select base Generals folder (optional)");
        pickBase.setOnClickListener(v -> beginPick(FolderPickerActivity.MODE_BASE));
        root.addView(pickBase);

        playButton = new Button(this);
        playButton.setText("Play");
        playButton.setTextSize(18);
        playButton.setOnClickListener(v -> startGame());
        LinearLayout.LayoutParams playParams = new LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT);
        playParams.topMargin = dp(20);
        root.addView(playButton, playParams);

        TextView help = new TextView(this);
        help.setText("Your own Zero Hour game files are required. The launcher accepts a folder containing INIZH.big and INI.big, or a Zero Hour folder with a separate base Generals folder containing INI.big. Online community data is downloaded or copied from an earlier install on first play.");
        help.setTextSize(14);
        help.setTextColor(0xFF4A534A);
        help.setPadding(0, dp(24), 0, dp(12));
        root.addView(help);

        File defaultDir = GameFolder.defaultGameDir(this);
        if (defaultDir != null) {
            TextView adbHelp = new TextView(this);
            adbHelp.setText("For adb transfer, place the files in:\n" + defaultDir.getAbsolutePath());
            adbHelp.setTextSize(13);
            adbHelp.setTextColor(0xFF586258);
            adbHelp.setTextIsSelectable(true);
            root.addView(adbHelp);
        }

        setContentView(scroll);
        refresh();
    }

    @Override
    protected void onResume() {
        super.onResume();
        refresh();
        if (awaitingStorage && GameFolder.hasStorageAccess(this) && pendingMode != null) {
            awaitingStorage = false;
            launchPicker(pendingMode);
        }
    }

    private void beginPick(String mode) {
        DiagnosticLog.log("beginPick mode=" + mode + " access=" + GameFolder.hasStorageAccess(this));
        pendingMode = mode;
        if (!GameFolder.hasStorageAccess(this)) {
            awaitingStorage = true;
            requestStorageAccess();
            return;
        }
        launchPicker(mode);
    }

    private void requestStorageAccess() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.R) {
            try {
                Intent intent = new Intent(Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION,
                        Uri.parse("package:" + getPackageName()));
                startActivity(intent);
            } catch (Exception e) {
                try {
                    startActivity(new Intent(Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION));
                } catch (Exception ignored) {
                    awaitingStorage = false;
                    Toast.makeText(this, "Storage permission screen is unavailable", Toast.LENGTH_LONG).show();
                }
            }
        } else {
            requestPermissions(new String[] {
                    Manifest.permission.READ_EXTERNAL_STORAGE,
                    Manifest.permission.WRITE_EXTERNAL_STORAGE
            }, REQUEST_STORAGE);
        }
    }

    @Override
    public void onRequestPermissionsResult(int requestCode, String[] permissions, int[] grantResults) {
        super.onRequestPermissionsResult(requestCode, permissions, grantResults);
        if (requestCode != REQUEST_STORAGE) {
            return;
        }
        boolean granted = grantResults.length > 0
                && grantResults[0] == PackageManager.PERMISSION_GRANTED;
        awaitingStorage = false;
        if (granted && pendingMode != null) {
            launchPicker(pendingMode);
        } else {
            Toast.makeText(this, "Folder access is required to choose game files", Toast.LENGTH_LONG).show();
        }
    }

    private void launchPicker(String mode) {
        Intent intent = new Intent(this, FolderPickerActivity.class);
        intent.putExtra(FolderPickerActivity.EXTRA_MODE, mode);
        startActivityForResult(intent,
                FolderPickerActivity.MODE_BASE.equals(mode) ? REQUEST_PICK_BASE : REQUEST_PICK_GAME);
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        super.onActivityResult(requestCode, resultCode, data);
        if (resultCode != RESULT_OK || data == null) {
            return;
        }
        String path = data.getStringExtra(FolderPickerActivity.EXTRA_PATH);
        if (path == null) {
            return;
        }
        DiagnosticLog.log("folder result request=" + requestCode + " result=" + resultCode + " path=" + path);
        if (requestCode == REQUEST_PICK_BASE) {
            GameFolder.saveBasePath(this, path);
        } else if (requestCode == REQUEST_PICK_GAME) {
            GameFolder.saveGamePath(this, path);
        }
        refresh();
    }

    private void startGame() {
        if (preparing) {
            return;
        }
        DiagnosticLog.log("startGame ready=" + GameFolder.isReady(this));
        if (!GameFolder.isReady(this)) {
            Toast.makeText(this, "Select a valid game folder first", Toast.LENGTH_LONG).show();
            return;
        }
        if (!GameFolder.writeMarkers(this)) {
            DiagnosticLog.log("writeMarkers failed");
            Toast.makeText(this, "Could not save the game folder", Toast.LENGTH_LONG).show();
            return;
        }
        preparing = true;
        playButton.setEnabled(false);
        ProgressDialog dialog = new ProgressDialog(this);
        dialog.setTitle("Generals Online");
        dialog.setMessage("Preparing online data...");
        dialog.setCancelable(false);
        dialog.show();
        Context appContext = getApplicationContext();
        new Thread(() -> {
            String error = CommunityData.prepare(appContext, status -> runOnUiThread(() -> {
                if (!isFinishing() && !isDestroyed() && dialog.isShowing()) {
                    dialog.setMessage(status);
                }
            }));
            runOnUiThread(() -> {
                preparing = false;
                if (isFinishing() || isDestroyed()) {
                    return;
                }
                dialog.dismiss();
                if (error != null) {
                    DiagnosticLog.log("online data prepare failed: " + error);
                    playButton.setEnabled(GameFolder.isReady(this));
                    new AlertDialog.Builder(this)
                            .setTitle("Generals Online")
                            .setMessage(error)
                            .setPositiveButton(android.R.string.ok, null)
                            .show();
                    return;
                }
                DiagnosticLog.log("starting GameActivity");
                startActivity(new Intent(this, GameActivity.class));
            });
        }, "online-data").start();
    }

    private void refresh() {
        String game = GameFolder.preferredGamePath(this);
        File gameDir = game == null ? null : new File(game);
        String base = GameFolder.preferredBasePath(this, gameDir);
        boolean ready = game != null && GameFolder.hasZeroHour(gameDir) && base != null;

        if (ready) {
            summary.setText("Ready to play");
        } else if (game != null && GameFolder.hasZeroHour(gameDir)) {
            summary.setText("Zero Hour folder found. Select the base Generals folder containing INI.big.");
        } else {
            summary.setText("Select your Zero Hour game folder to begin.");
        }

        StringBuilder text = new StringBuilder();
        text.append("Zero Hour: ").append(game == null ? "Not selected" : game);
        text.append("\nBase Generals: ").append(base == null ? "Not found" : base);
        text.append("\nFile access: ").append(GameFolder.hasStorageAccess(this) ? "Granted" : "Not granted");
        paths.setText(text.toString());
        boolean canPlay = ready && !preparing;
        playButton.setEnabled(canPlay);
        playButton.setAlpha(canPlay ? 1f : 0.45f);
        DiagnosticLog.log("refresh game=" + game + " base=" + base + " ready=" + ready
                + " access=" + GameFolder.hasStorageAccess(this));
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
