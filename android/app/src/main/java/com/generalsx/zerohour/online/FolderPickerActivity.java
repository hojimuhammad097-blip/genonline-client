package com.generalsx.zerohour.online;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.view.View;
import android.view.ViewGroup;
import android.widget.AdapterView;
import android.widget.ArrayAdapter;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ListView;
import android.widget.TextView;
import android.widget.Toast;

import java.io.File;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;

public class FolderPickerActivity extends Activity {
    static final String EXTRA_MODE = "mode";
    static final String EXTRA_PATH = "path";
    static final String MODE_BASE = "base";
    private static final String UP = "..";

    private boolean pickingBase;
    private File currentDir;
    private TextView pathText;
    private TextView hintText;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        pickingBase = MODE_BASE.equals(getIntent().getStringExtra(EXTRA_MODE));

        File root = android.os.Environment.getExternalStorageDirectory();
        currentDir = root != null && root.isDirectory() ? root : new File("/storage/emulated/0");

        int pad = dp(20);
        LinearLayout layout = new LinearLayout(this);
        layout.setOrientation(LinearLayout.VERTICAL);
        layout.setPadding(pad, pad, pad, pad);
        layout.setBackgroundColor(0xFFF5F1E8);

        TextView title = new TextView(this);
        title.setText(pickingBase ? "Select base Generals folder" : "Select Zero Hour folder");
        title.setTextSize(24);
        title.setTextColor(0xFF172017);
        layout.addView(title);

        pathText = new TextView(this);
        pathText.setTextSize(15);
        pathText.setTextColor(0xFF232B23);
        pathText.setPadding(0, dp(12), 0, dp(4));
        layout.addView(pathText);

        hintText = new TextView(this);
        hintText.setTextSize(13);
        hintText.setTextColor(0xFF586258);
        hintText.setPadding(0, 0, 0, dp(8));
        layout.addView(hintText);

        ListView list = new ListView(this);
        layout.addView(list, new LinearLayout.LayoutParams(
                ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

        LinearLayout actions = new LinearLayout(this);
        actions.setOrientation(LinearLayout.HORIZONTAL);
        layout.addView(actions);

        Button cancel = new Button(this);
        cancel.setText("Cancel");
        cancel.setOnClickListener(v -> {
            setResult(RESULT_CANCELED);
            finish();
        });
        actions.addView(cancel, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        Button use = new Button(this);
        use.setText("Use this folder");
        use.setOnClickListener(v -> finishWithSelection());
        actions.addView(use, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));

        setContentView(layout);

        list.setOnItemClickListener((AdapterView<?> parent, View view, int position, long id) -> {
            String name = (String) parent.getItemAtPosition(position);
            if (UP.equals(name)) {
                File parentDir = currentDir.getParentFile();
                if (parentDir != null && parentDir.canRead()) {
                    currentDir = parentDir;
                    refresh(list);
                }
                return;
            }
            File next = new File(currentDir, name);
            if (next.isDirectory() && next.canRead()) {
                currentDir = next;
                refresh(list);
            }
        });

        refresh(list);
    }

    private void refresh(ListView list) {
        pathText.setText(currentDir.getAbsolutePath());
        boolean valid = pickingBase ? GameFolder.hasBase(currentDir) : GameFolder.hasZeroHour(currentDir);
        hintText.setText(pickingBase
                ? (valid ? "INI.big found." : "Choose the folder containing INI.big.")
                : (valid ? "INIZH.big found." : "Choose the folder containing INIZH.big."));

        List<String> entries = new ArrayList<>();
        if (currentDir.getParentFile() != null) {
            entries.add(UP);
        }
        File[] children = currentDir.listFiles();
        if (children == null) {
            Toast.makeText(this, "Cannot read this folder", Toast.LENGTH_SHORT).show();
        } else {
            List<File> dirs = new ArrayList<>();
            for (File child : children) {
                if (child.isDirectory() && !child.getName().startsWith(".")) {
                    dirs.add(child);
                }
            }
            Collections.sort(dirs, Comparator.comparing(File::getName, String.CASE_INSENSITIVE_ORDER));
            for (File dir : dirs) {
                entries.add(dir.getName());
            }
        }
        list.setAdapter(new ArrayAdapter<>(this, android.R.layout.simple_list_item_1, entries));
    }

    private void finishWithSelection() {
        boolean valid = pickingBase ? GameFolder.hasBase(currentDir) : GameFolder.hasZeroHour(currentDir);
        if (!valid) {
            Toast.makeText(this, pickingBase
                    ? "INI.big was not found in this folder"
                    : "INIZH.big was not found in this folder", Toast.LENGTH_LONG).show();
            return;
        }
        Intent result = new Intent();
        result.putExtra(EXTRA_PATH, currentDir.getAbsolutePath());
        setResult(RESULT_OK, result);
        finish();
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
