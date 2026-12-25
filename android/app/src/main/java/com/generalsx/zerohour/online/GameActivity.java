package com.generalsx.zerohour.online;

import android.content.Intent;
import android.content.pm.ActivityInfo;
import android.os.Bundle;
import android.widget.Toast;

import org.libsdl.app.SDLActivity;

public class GameActivity extends SDLActivity {
    static {
        DiagnosticLog.log("GameActivity class loaded");
    }

    @Override
    protected String[] getLibraries() {
        return new String[] { "SDL3", "main" };
    }

    @Override
    public void setOrientationBis(int width, int height, boolean resizable, String hint) {
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_USER_LANDSCAPE);
    }

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        DiagnosticLog.installUncaughtHandler();
        DiagnosticLog.log("GameActivity.onCreate ready=" + GameFolder.isReady(this));
        setRequestedOrientation(ActivityInfo.SCREEN_ORIENTATION_USER_LANDSCAPE);
        if (!GameFolder.isReady(this) || !GameFolder.writeMarkers(this)) {
            DiagnosticLog.log("GameActivity data check failed");
            Toast.makeText(this, "Select a valid Zero Hour game folder", Toast.LENGTH_LONG).show();
            startActivity(new Intent(this, SetupActivity.class));
            finish();
            return;
        }
        DiagnosticLog.log("GameActivity baseline pack=" + BaselinePack.install(this));
        String dataError = CommunityData.configureExisting(this);
        if (dataError != null) {
            DiagnosticLog.log("GameActivity online data missing: " + dataError);
            Toast.makeText(this, dataError, Toast.LENGTH_LONG).show();
            startActivity(new Intent(this, SetupActivity.class));
            finish();
            return;
        }
        TrustBundle.install(this);
        DiagnosticLog.log("GameActivity calling SDLActivity.onCreate");
        super.onCreate(savedInstanceState);
        DiagnosticLog.log("GameActivity SDLActivity.onCreate returned");
    }
}
