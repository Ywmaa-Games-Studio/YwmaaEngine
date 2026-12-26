package com.ywmaa.ywmaaengine;

import android.app.Activity;
import android.app.Fragment;
import android.content.ClipData;
import android.content.ContentResolver;
import android.content.Context;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.ParcelFileDescriptor;
import android.os.SystemClock;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.system.ErrnoException;
import android.system.Os;
import android.system.OsConstants;
import android.util.Log;
import android.webkit.MimeTypeMap;

import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * The system's file dialogs, and the files that were chosen there, for shell_android.c.
 *
 * Each dialog is a fragment without a view: Android brings it back, and gives it the answer, also if the app was stopped
 * while the dialog was open. What was chosen is told apart by a number, its reference.
 */
@SuppressWarnings("deprecation")  // Fragments of the system: what replaced them is a library of its own.
public final class FileDialogs extends Fragment {
    private static final String TAG = "YwmaaEngine";
    private static final int OPEN = 0, SAVE = 1, FOLDER = 2;               // E_PLATFORM_FILE_DIALOG
    private static final int CHOSEN = 0, CANCELLED = 1, FAILED = 2;        // E_PLATFORM_FILE_DIALOG_RESULT
    private static final int IS_FOLDER = 1, IS_LISTED = 2, IS_WRITABLE = 4;
    private static final int ENTRIES_MAX = 10000, MILLISECONDS_MAX = 3000;  // what is read of a folder before the answer
    private static final int OPENED_MAX = 64;  // files that are opened before the answer. More are opened when they are read
    private static final String[] COLUMNS = {Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE,
                                             Document.COLUMN_SIZE, Document.COLUMN_LAST_MODIFIED, Document.COLUMN_FLAGS};
    // Differs after the app was stopped and started again.
    private static final long RUN = System.currentTimeMillis() ^ SystemClock.elapsedRealtimeNanos();

    private static native void nativeAnswer(int request, int purpose, boolean isLate, int result, int[] numbers, long[] sizes, byte[][] names);
    private static native void nativeListed(int node, int[] numbers, long[] sizes, byte[][] names);
    private static native void nativeSaved(int node, boolean isSaved, long size);

    private static Context context;
    private static boolean isReady;
    private static final ArrayList<Runnable> early = new ArrayList<>();  // answers from before the engine was there
    private static final ArrayList<Entry> entries = new ArrayList<>();
    private static ExecutorService saver;

    /** A file or folder. */
    private static final class Entry {
        Uri uri;  // null: still to be made
        final Entry parent;
        final String name;
        final boolean isFolder;
        ParcelFileDescriptor file;  // open for reading, if it was opened before the answer
        Entry(Uri uri, Entry parent, String name, boolean isFolder) {
            this.uri = uri;
            this.parent = parent;
            this.name = name;
            this.isFolder = isFolder;
        }
    }

    /** What the engine is told about files. parent: an earlier one here, or -1. */
    private static final class Found {
        final ArrayList<int[]> numbers = new ArrayList<>();
        final ArrayList<long[]> sizes = new ArrayList<>();
        final ArrayList<byte[]> names = new ArrayList<>();
        int add(int parent, Entry entry, int flags, long size, long modified) {
            numbers.add(new int[] {parent, entryAdd(entry), flags | (entry.isFolder ? IS_FOLDER : 0)});
            sizes.add(new long[] {size, modified / 1000});
            names.add(entry.name.getBytes(StandardCharsets.UTF_8));
            return numbers.size() - 1;
        }
        int[] numbers() {
            final int[] all = new int[numbers.size() * 3];
            for (int i = 0; i < numbers.size(); i++) System.arraycopy(numbers.get(i), 0, all, i * 3, 3);
            return all;
        }
        long[] sizes() {
            final long[] all = new long[sizes.size() * 2];
            for (int i = 0; i < sizes.size(); i++) System.arraycopy(sizes.get(i), 0, all, i * 2, 2);
            return all;
        }
        byte[][] names() { return names.toArray(new byte[0][]); }
    }

    private static int entryAdd(Entry entry) {
        synchronized (entries) {
            entries.add(entry);
            return entries.size();
        }
    }

    private static Entry entryGet(int reference) {
        synchronized (entries) {
            return reference > 0 && reference <= entries.size() ? entries.get(reference - 1) : null;
        }
    }

    //START The engine calls these, on any of its threads
    /** Once, before the rest. Then the answers come, also those from before. */
    public static void start(Activity activity) {
        final ArrayList<Runnable> waiting;
        synchronized (early) {
            context = activity.getApplicationContext();
            isReady = true;
            waiting = new ArrayList<>(early);
            early.clear();
        }
        for (Runnable answer : waiting) answer.run();
    }

    public static void open(final Activity activity, int request, int purpose, int kind, boolean isMultiple, byte[] patterns, byte[] name, int folder) {
        final Entry start = entryGet(folder);
        final Intent intent = intentMake(kind, isMultiple, new String(patterns, StandardCharsets.UTF_8), new String(name, StandardCharsets.UTF_8), start != null ? start.uri : null);
        final FileDialogs dialog = new FileDialogs();
        dialog.request = request;
        dialog.purpose = purpose;
        dialog.kind = kind;
        dialog.run = RUN;
        dialog.intent = intent;
        activity.runOnUiThread(new Runnable() {
            @Override public void run() {
                try {
                    activity.getFragmentManager().beginTransaction().add(dialog, tag(dialog.request)).commitAllowingStateLoss();
                } catch (RuntimeException error) {
                    dialog.fail(error);
                }
            }
        });
    }

    public static void cancel(final Activity activity, final int request) {
        activity.runOnUiThread(new Runnable() {
            @Override public void run() {
                final Fragment dialog = activity.getFragmentManager().findFragmentByTag(tag(request));
                if (dialog == null) return;
                try {  // coming to the front closes what is above, and that is answered as cancelled
                    activity.startActivity(new Intent(activity, activity.getClass()).addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP | Intent.FLAG_ACTIVITY_SINGLE_TOP));
                } catch (RuntimeException error) {
                    Log.w(TAG, "The file dialog stays open: " + error);
                }
            }
        });
    }

    /** A file descriptor that the caller closes and that can jump, or -1. */
    public static int read(int reference) {
        final Entry entry = entryGet(reference);
        if (entry == null) return -1;
        try {
            synchronized (entry) {
                if (entry.file != null) return entry.file.dup().detachFd();
                return fileOpen(entry).detachFd();
            }
        } catch (Exception error) {
            Log.e(TAG, "Can't read " + entry.name + ": " + error);
            return -1;
        }
    }

    /** Copies a file of the engine into it, on another thread. Closes the descriptor. */
    public static void save(int reference, final int descriptor, final int node) {
        final Entry entry = entryGet(reference);
        inOrder(new Runnable() {
            @Override public void run() {
                long size = -1;
                try (ParcelFileDescriptor from = ParcelFileDescriptor.adoptFd(descriptor)) {
                    if (entry == null) throw new IOException("the program was done with it");
                    size = contentSet(entry, from);
                } catch (Exception error) {
                    Log.e(TAG, "Can't save a file: " + error);
                }
                nativeSaved(node, size >= 0, size);
            }
        });
    }

    /** It is made when it is needed. */
    public static int create(int parent, byte[] name, boolean isFolder) {
        final Entry folder = entryGet(parent);
        if (folder == null) return 0;
        final Entry entry = new Entry(null, folder, new String(name, StandardCharsets.UTF_8), isFolder);
        if (isFolder) {
            inOrder(new Runnable() {
                @Override public void run() {
                    try {
                        uriOf(entry);
                    } catch (Exception error) {
                        Log.e(TAG, "Can't make the folder " + entry.name + ": " + error);
                    }
                }
            });
        }
        return entryAdd(entry);
    }

    public static void remove(int reference) {
        final Entry entry = entryGet(reference);
        if (entry == null) return;
        inOrder(new Runnable() {
            @Override public void run() {
                try {
                    DocumentsContract.deleteDocument(context.getContentResolver(), uriOf(entry));
                } catch (Exception error) {
                    Log.e(TAG, "Can't remove " + entry.name + ": " + error);
                }
            }
        });
        release(reference);
    }

    public static void release(int reference) {
        final Entry entry = entryGet(reference);
        if (entry == null) return;
        synchronized (entries) {
            entries.set(reference - 1, null);
        }
        synchronized (entry) {
            fileClose(entry);
        }
    }

    /** What is in a folder, without its folders' content. Waits for the system. */
    public static boolean list(int reference, int node) {
        final Entry folder = entryGet(reference);
        if (folder == null) return false;
        try {
            final Found found = new Found();
            children(folder, -1, found);
            nativeListed(node, found.numbers(), found.sizes(), found.names());
            return true;
        } catch (Exception error) {
            Log.e(TAG, "Can't read the folder " + folder.name + ": " + error);
            return false;
        }
    }
    //END The engine calls these

    //START The dialog
    private int request, purpose, kind;
    private long run;
    private Intent intent;  // null after the app was stopped: the dialog is there already

    private static String tag(int request) {
        return "ywmaa_file_dialog_" + RUN + "_" + request;
    }

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        if (saved != null) {
            request = saved.getInt("request");
            purpose = saved.getInt("purpose");
            kind = saved.getInt("kind");
            run = saved.getLong("run");
            return;
        }
        try {
            startActivityForResult(intent, 1);
        } catch (RuntimeException error) {  // such as a device without such a dialog
            fail(error);
            leave();
        }
    }

    @Override public void onSaveInstanceState(Bundle out) {
        super.onSaveInstanceState(out);
        out.putInt("request", request);
        out.putInt("purpose", purpose);
        out.putInt("kind", kind);
        out.putLong("run", run);
    }

    private void leave() {
        if (getFragmentManager() != null) getFragmentManager().beginTransaction().remove(this).commitAllowingStateLoss();
    }

    private void fail(Exception error) {
        Log.e(TAG, "The file dialog failed: " + error);
        answer(FAILED, new Found());
    }

    private void answer(final int result, final Found found) {
        final Runnable send = new Runnable() {
            @Override public void run() {
                nativeAnswer(request, purpose, run != RUN, result, found.numbers(), found.sizes(), found.names());
            }
        };
        synchronized (early) {
            if (!isReady) {
                early.add(send);
                return;
            }
        }
        send.run();
    }

    @Override public void onActivityResult(int code, int result, Intent data) {
        final ArrayList<Uri> uris = new ArrayList<>();
        if (result == Activity.RESULT_OK && data != null) {
            final ClipData several = data.getClipData();
            for (int i = 0; several != null && i < several.getItemCount(); i++) {
                if (several.getItemAt(i).getUri() != null) uris.add(several.getItemAt(i).getUri());
            }
            if (uris.isEmpty() && data.getData() != null) uris.add(data.getData());
        }
        final Context application = getActivity().getApplicationContext();
        leave();
        if (uris.isEmpty()) {
            answer(CANCELLED, new Found());
            return;
        }
        // Asking the provider can take long, such as for a file that is only on the internet.
        new Thread(new Runnable() {
            @Override public void run() {
                synchronized (early) {
                    context = application;
                }
                try {
                    final Found found = new Found();
                    for (Uri uri : uris) {
                        if (kind == FOLDER) folderAdd(uri, found);
                        else fileAdd(uri, found);
                    }
                    answer(CHOSEN, found);
                } catch (Exception error) {
                    fail(error);
                }
            }
        }, "File dialog").start();
    }

    private static String typeOf(String name) {
        final int dot = name.lastIndexOf('.');
        return dot < 0 ? null : MimeTypeMap.getSingleton().getMimeTypeFromExtension(name.substring(dot + 1).toLowerCase(Locale.ROOT));
    }

    // patterns: for each filter a line such as "*.png;*.jpg". This dialog has no list of filters to choose from, so it shows
    // the files of all, and every file if one of them can't be said as a type.
    private static Intent intentMake(int kind, boolean isMultiple, String patterns, String name, Uri start) {
        if (kind == FOLDER) {
            final Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE);
            if (start != null && Build.VERSION.SDK_INT >= 26) intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI, start);
            return intent;
        }
        final LinkedHashSet<String> types = new LinkedHashSet<>();
        boolean takesAll = patterns.isEmpty();
        for (String pattern : patterns.split("[;\n]")) {
            if (pattern.isEmpty()) continue;
            final String type = pattern.lastIndexOf('*') == 0 && pattern.startsWith("*.") ? typeOf(pattern) : null;
            if (type == null) takesAll = true;
            else types.add(type);
        }
        final Intent intent = new Intent(kind == SAVE ? Intent.ACTION_CREATE_DOCUMENT : Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        if (start != null && Build.VERSION.SDK_INT >= 26) intent.putExtra(DocumentsContract.EXTRA_INITIAL_URI, start);
        if (kind == SAVE) {
            // The system adds the type's ending to a name that has another one.
            final String own = typeOf(name);
            intent.setType(own != null ? own : name.indexOf('.') < 0 && !types.isEmpty() ? types.iterator().next() : "application/octet-stream");
            intent.putExtra(Intent.EXTRA_TITLE, name);
            return intent;
        }
        intent.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, isMultiple);
        if (takesAll || types.isEmpty()) {
            intent.setType("*/*");
        } else if (types.size() == 1) {
            intent.setType(types.iterator().next());
        } else {
            intent.setType("*/*");
            intent.putExtra(Intent.EXTRA_MIME_TYPES, types.toArray(new String[0]));
        }
        return intent;
    }
    //END The dialog

    //START Files
    private static void inOrder(Runnable work) {
        synchronized (early) {
            if (saver == null) saver = Executors.newSingleThreadExecutor();
            saver.execute(work);
        }
    }

    private static long number(Cursor cursor, int column) {
        return cursor.isNull(column) ? 0 : cursor.getLong(column);
    }

    private static String text(Cursor cursor, int column, String otherwise) {
        final String text = cursor.isNull(column) ? null : cursor.getString(column);
        return text == null || text.isEmpty() ? otherwise : text;
    }

    private void fileAdd(Uri uri, Found found) {
        String name = "file";
        long size = 0, modified = 0, flags = 0;
        try (Cursor cursor = context.getContentResolver().query(uri, COLUMNS, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                name = text(cursor, 1, name);
                size = number(cursor, 3);
                modified = number(cursor, 4);
                flags = number(cursor, 5);
            }
        } catch (RuntimeException error) {
            Log.w(TAG, "Nothing is known about a chosen file: " + error);
        }
        final Entry entry = new Entry(uri, null, name, false);
        if (kind == OPEN && found.numbers.size() < OPENED_MAX) {
            try {
                entry.file = fileOpen(entry);
                size = Math.max(entry.file.getStatSize(), 0);
            } catch (Exception error) {
                Log.e(TAG, "Can't open " + name + ": " + error);  // and again when the program tries
            }
        }
        found.add(-1, entry, kind == SAVE || (flags & Document.FLAG_SUPPORTS_WRITE) != 0 ? IS_WRITABLE : 0, size, modified);
    }

    private static void folderAdd(Uri tree, Found found) {
        final Uri uri = DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree));
        String name = "folder";
        long flags = 0;
        try (Cursor cursor = context.getContentResolver().query(uri, COLUMNS, null, null, null)) {
            if (cursor != null && cursor.moveToFirst()) {
                name = text(cursor, 1, name);
                flags = number(cursor, 5);
            }
        }
        final long start = SystemClock.elapsedRealtime();
        found.add(-1, new Entry(uri, null, name, true), (flags & Document.FLAG_DIR_SUPPORTS_CREATE) != 0 ? IS_WRITABLE : 0, 0, 0);
        // The folders near the top first. What is left is read when the program looks there.
        for (int i = 0; i < found.numbers.size(); i++) {
            if (i > 0 && (found.numbers.size() >= ENTRIES_MAX || SystemClock.elapsedRealtime() - start > MILLISECONDS_MAX)) break;
            final int[] numbers = found.numbers.get(i);
            if ((numbers[2] & IS_FOLDER) == 0) continue;
            children(entryGet(numbers[1]), i, found);
            numbers[2] |= IS_LISTED;
        }
    }

    private static void children(Entry folder, int index, Found found) {
        final Uri uri;
        try {
            uri = uriOf(folder);
        } catch (IOException error) {
            throw new IllegalStateException(error);
        }
        final Uri all = DocumentsContract.buildChildDocumentsUriUsingTree(uri, DocumentsContract.getDocumentId(uri));
        try (Cursor cursor = context.getContentResolver().query(all, COLUMNS, null, null, null)) {
            if (cursor == null) throw new IllegalStateException("no answer");
            while (cursor.moveToNext()) {
                final boolean isFolder = Document.MIME_TYPE_DIR.equals(text(cursor, 2, ""));
                final Entry entry = new Entry(DocumentsContract.buildDocumentUriUsingTree(uri, cursor.getString(0)), folder, text(cursor, 1, "file"), isFolder);
                found.add(index, entry, 0, isFolder ? 0 : number(cursor, 3), number(cursor, 4));
            }
        }
    }

    // Makes the file or folder, if the program made it and it isn't there yet.
    private static Uri uriOf(Entry entry) throws IOException {
        synchronized (entry) {
            if (entry.uri == null) {
                final String type = entry.isFolder ? Document.MIME_TYPE_DIR : typeOf(entry.name);
                entry.uri = DocumentsContract.createDocument(context.getContentResolver(), uriOf(entry.parent), type != null ? type : "application/octet-stream", entry.name);
                if (entry.uri == null) throw new IOException("it couldn't be made");
            }
            return entry.uri;
        }
    }

    private static void fileClose(Entry entry) {
        try {
            if (entry.file != null) entry.file.close();
        } catch (IOException ignored) {
            // It was only read.
        }
        entry.file = null;
    }

    private static void copy(ParcelFileDescriptor from, ParcelFileDescriptor to) throws IOException {
        final InputStream in = new FileInputStream(from.getFileDescriptor());
        final OutputStream out = new FileOutputStream(to.getFileDescriptor());
        final byte[] part = new byte[256 * 1024];
        for (int count = in.read(part); count >= 0; count = in.read(part)) out.write(part, 0, count);
    }

    // Some providers send a file through a pipe, where nothing can jump. Then it is copied first.
    private static ParcelFileDescriptor fileOpen(Entry entry) throws IOException {
        final ParcelFileDescriptor file = context.getContentResolver().openFileDescriptor(uriOf(entry), "r");
        if (file == null) throw new IOException("the provider doesn't answer");
        try {
            Os.lseek(file.getFileDescriptor(), 0, OsConstants.SEEK_CUR);
            return file;
        } catch (ErrnoException error) {
            final File path = File.createTempFile("picked", null, context.getCacheDir());
            final ParcelFileDescriptor whole = ParcelFileDescriptor.open(path, ParcelFileDescriptor.MODE_READ_WRITE);
            path.delete();  // it goes when it is closed
            copy(file, whole);
            file.checkError();
            file.close();
            return whole;
        }
    }

    private static long contentSet(Entry entry, ParcelFileDescriptor from) throws IOException {
        final ContentResolver resolver = context.getContentResolver();
        final Uri uri = uriOf(entry);
        ParcelFileDescriptor to;
        try {
            to = resolver.openFileDescriptor(uri, "wt");
        } catch (IOException | RuntimeException error) {
            to = resolver.openFileDescriptor(uri, "w");  // not all know the other
        }
        if (to == null) throw new IOException("the provider doesn't answer");
        final long size = from.getStatSize();
        try {
            copy(from, to);
            try {
                Os.ftruncate(to.getFileDescriptor(), size);  // it may have been longer
                Os.fsync(to.getFileDescriptor());
            } catch (ErrnoException error) {
                if (error.errno != OsConstants.EINVAL && error.errno != OsConstants.EROFS && error.errno != OsConstants.ESPIPE) throw new IOException(error);  // those: a pipe
            }
        } finally {
            to.close();
        }
        synchronized (entry) {
            fileClose(entry);  // the old content
        }
        return size;
    }
    //END Files
}
