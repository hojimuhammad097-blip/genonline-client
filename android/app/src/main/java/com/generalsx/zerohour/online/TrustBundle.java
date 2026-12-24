package com.generalsx.zerohour.online;

import android.content.Context;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

final class TrustBundle {
    private static final String FILE_NAME = "cacert.pem";

    private TrustBundle() {
    }

    static File install(Context context) {
        File target = new File(context.getFilesDir(), FILE_NAME);
        try (InputStream in = context.getResources().openRawResource(R.raw.cacert);
             OutputStream out = new FileOutputStream(target)) {
            byte[] buffer = new byte[16384];
            int read;
            while ((read = in.read(buffer)) != -1) {
                out.write(buffer, 0, read);
            }
            DiagnosticLog.log("trust bundle installed size=" + target.length());
            return target;
        } catch (IOException e) {
            DiagnosticLog.log("trust bundle install failed " + e);
            return null;
        }
    }
}
