package com.ywmaa.ywmaaengine;

import android.app.Activity;
import android.content.Context;
import android.graphics.Rect;
import android.os.Build;
import android.text.Editable;
import android.text.InputType;
import android.text.Selection;
import android.text.SpannableStringBuilder;
import android.text.TextDirectionHeuristics;
import android.view.KeyCharacterMap;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewTreeObserver;
import android.view.WindowInsets;
import android.view.inputmethod.BaseInputConnection;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.ExtractedText;
import android.view.inputmethod.ExtractedTextRequest;
import android.view.inputmethod.InputConnection;
import android.view.inputmethod.InputMethodManager;

import java.nio.charset.StandardCharsets;

/**
 * The on-screen keyboard's connection to the engine (platform_android_text.c). Keyboards edit a text
 * field: they suggest, correct and replace words that are already there. The engine's text fields are
 * drawn by the engine, so this keeps a copy of what was typed for the keyboard to edit, and tells the
 * engine what changed.
 *
 * Everything here runs on Android's main thread, but for unicode() and the public calls that post to it.
 */
public final class TextInput extends View {
    // The same as E_PLATFORM_TEXT_INPUT_TYPE.
    private static final int TYPE_TEXT = 0, TYPE_NUMBER = 1, TYPE_PASSWORD = 2, TYPE_EMAIL = 3, TYPE_URL = 4;
    // The most characters to delete that the keyboard never saw.
    private static final int MAX_UNSEEN_DELETE = 64;

    private final InputMethodManager manager;
    private final Rect visible = new Rect();
    private boolean active;
    private int type;
    private boolean multiline;
    // Which text field this is, by the engine's count. The engine ignores edits of earlier ones.
    private int field;
    private int inset;

    // The keyboard's copy, and what the engine has of it: the accepted text, its cursor, the composed text.
    private SpannableStringBuilder mirror = new SpannableStringBuilder();
    private String sentText = "";
    private int sentCursor;
    private int batchDepth;

    private static native void nativeEdit(int field, int moveBefore, int backspaces, byte[] insert, int moveAfter,
                                          byte[] composition, int compositionStart, int compositionEnd);
    private static native void nativeKey(int field, int keyCode);
    private static native void nativeInset(int pixels);

    /** Any thread. */
    public TextInput(final Activity activity) {
        super(activity);
        manager = (InputMethodManager) activity.getSystemService(Context.INPUT_METHOD_SERVICE);
        activity.runOnUiThread(new Runnable() {
            @Override public void run() {
                setFocusable(true);
                setFocusableInTouchMode(true);
                activity.addContentView(TextInput.this, new ViewGroup.LayoutParams(1, 1));
                watchInset(activity.getWindow().getDecorView());
            }
        });
    }

    /** Any thread: a text field has focus, or none has. Also brings back a keyboard the user closed. */
    public void set(final boolean active, final int type, final boolean multiline, final int field) {
        post(new Runnable() {
            @Override public void run() {
                TextInput.this.active = active;
                TextInput.this.type = type;
                TextInput.this.multiline = multiline;
                TextInput.this.field = field;
                forget();
                if (active) {
                    requestFocus();
                    manager.restartInput(TextInput.this);
                    manager.showSoftInput(TextInput.this, 0);
                } else {
                    manager.hideSoftInputFromWindow(getWindowToken(), 0);
                    manager.restartInput(TextInput.this);
                }
            }
        });
    }

    /** Any thread: the character a key of a real keyboard types, or 0. */
    public static int unicode(int device, int keyCode, int metaState) {
        try {
            int character = KeyCharacterMap.load(device).get(keyCode, metaState);
            return (character & KeyCharacterMap.COMBINING_ACCENT) != 0 ? 0 : character;
        } catch (KeyCharacterMap.UnavailableException e) {
            return 0;
        }
    }

    private void forget() {
        mirror = new SpannableStringBuilder();
        Selection.setSelection(mirror, 0);
        sentText = "";
        sentCursor = 0;
        batchDepth = 0;
    }

    //START Keyboard height
    private void watchInset(final View root) {
        if (Build.VERSION.SDK_INT >= 30) {
            root.setOnApplyWindowInsetsListener(new OnApplyWindowInsetsListener() {
                @Override public WindowInsets onApplyWindowInsets(View view, WindowInsets insets) {
                    insetSet(insets.getInsets(WindowInsets.Type.ime()).bottom);
                    return view.onApplyWindowInsets(insets);
                }
            });
            return;
        }
        root.getViewTreeObserver().addOnGlobalLayoutListener(new ViewTreeObserver.OnGlobalLayoutListener() {
            @Override public void onGlobalLayout() {
                root.getWindowVisibleDisplayFrame(visible);
                int covered = root.getHeight() - visible.bottom;
                // Less is a navigation bar.
                insetSet(covered > root.getHeight() / 6 ? covered : 0);
            }
        });
    }

    private void insetSet(int pixels) {
        if (pixels == inset) return;
        inset = pixels;
        nativeInset(pixels);
    }
    //END Keyboard height

    //START Keyboard connection
    @Override public boolean onCheckIsTextEditor() {
        return active;
    }

    @Override public InputConnection onCreateInputConnection(EditorInfo info) {
        if (!active) return null;
        switch (type) {
            case TYPE_NUMBER:
                info.inputType = InputType.TYPE_CLASS_NUMBER | InputType.TYPE_NUMBER_FLAG_SIGNED | InputType.TYPE_NUMBER_FLAG_DECIMAL;
                break;
            case TYPE_PASSWORD:
                info.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_PASSWORD;
                break;
            case TYPE_EMAIL:
                info.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_EMAIL_ADDRESS;
                break;
            case TYPE_URL:
                info.inputType = InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI;
                break;
            default:
                info.inputType = InputType.TYPE_CLASS_TEXT;
                break;
        }
        if (multiline && type == TYPE_TEXT) info.inputType |= InputType.TYPE_TEXT_FLAG_MULTI_LINE;
        // Without these a keyboard in landscape covers the whole screen with a text field of its own.
        info.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN | EditorInfo.IME_FLAG_NO_EXTRACT_UI |
                          (multiline ? EditorInfo.IME_FLAG_NO_ENTER_ACTION : EditorInfo.IME_ACTION_DONE);
        info.initialSelStart = Selection.getSelectionStart(mirror);
        info.initialSelEnd = Selection.getSelectionEnd(mirror);
        return new Connection();
    }

    private static byte[] utf8(String text) {
        return text.getBytes(StandardCharsets.UTF_8);
    }

    private static int characters(String text, int start, int end) {
        return text.codePointCount(start, end);
    }

    // How many arrow presses cross this text: marks go with the letter before them.
    private static int steps(String text, int start, int end) {
        int count = 0;
        for (int i = start; i < end; ) {
            int c = text.codePointAt(i);
            int kind = Character.getType(c);
            if (kind != Character.NON_SPACING_MARK && kind != Character.ENCLOSING_MARK && kind != Character.FORMAT) ++count;
            i += Character.charCount(c);
        }
        return count;
    }

    // From one place in the text to another in presses of the arrow keys, right positive. They go the
    // way they point, so in Arabic forward is left.
    private static int arrows(String text, int from, int to) {
        if (from == to) return 0;
        int count = from < to ? steps(text, from, to) : -steps(text, to, from);
        int start = text.lastIndexOf('\n', Math.min(from, to) - 1) + 1;
        return TextDirectionHeuristics.FIRSTSTRONG_LTR.isRtl(text, start, text.length() - start) ? -count : count;
    }

    // Tells the engine what changed since the last time, and the keyboard that it was done.
    private void sync() {
        if (batchDepth > 0) return;
        int composedStart = BaseInputConnection.getComposingSpanStart(mirror);
        int composedEnd = BaseInputConnection.getComposingSpanEnd(mirror);
        if (composedStart > composedEnd) {
            int swapped = composedStart;
            composedStart = composedEnd;
            composedEnd = swapped;
        }
        int selectionStart = Math.max(0, Math.min(Selection.getSelectionStart(mirror), Selection.getSelectionEnd(mirror)));
        int selectionEnd = Math.max(0, Math.max(Selection.getSelectionStart(mirror), Selection.getSelectionEnd(mirror)));

        String all = mirror.toString();
        String text = all;
        String composed = "";
        int cursor = selectionEnd;
        if (composedStart >= 0 && composedEnd > composedStart) {
            composed = all.substring(composedStart, composedEnd);
            text = all.substring(0, composedStart) + all.substring(composedEnd);
            cursor = composedStart;
        }

        // The accepted text differs between what both have in common at the start and at the end.
        int most = Math.min(sentText.length(), text.length());
        int prefix = 0;
        while (prefix < most && sentText.charAt(prefix) == text.charAt(prefix)) ++prefix;
        if (prefix > 0 && Character.isHighSurrogate(text.charAt(prefix - 1))) --prefix;
        int suffix = 0;
        while (suffix < most - prefix && sentText.charAt(sentText.length() - 1 - suffix) == text.charAt(text.length() - 1 - suffix)) ++suffix;
        if (suffix > 0 && Character.isLowSurrogate(text.charAt(text.length() - suffix))) --suffix;

        int sentEnd = sentText.length() - suffix;
        int textEnd = text.length() - suffix;
        boolean changed = prefix < sentEnd || prefix < textEnd;
        int moveBefore = changed ? arrows(sentText, sentCursor, sentEnd) : 0;
        int moveAfter = arrows(text, changed ? textEnd : sentCursor, cursor);
        int composedCursorStart = Math.max(0, Math.min(composed.length(), selectionStart - composedStart));
        int composedCursorEnd = Math.max(0, Math.min(composed.length(), selectionEnd - composedStart));
        nativeEdit(field, moveBefore, characters(sentText, prefix, sentEnd), utf8(text.substring(prefix, textEnd)), moveAfter,
                   utf8(composed), utf8(composed.substring(0, composedCursorStart)).length, utf8(composed.substring(0, composedCursorEnd)).length);
        sentText = text;
        sentCursor = cursor;
        manager.updateSelection(this, selectionStart, selectionEnd, composed.isEmpty() ? -1 : composedStart, composed.isEmpty() ? -1 : composedEnd);
    }

    private final class Connection extends BaseInputConnection {
        // An earlier connection may still get calls after the keyboard moved to another field.
        private final int connectionField = field;

        Connection() {
            super(TextInput.this, true);
        }

        private boolean isStale() {
            return connectionField != field || !active;
        }

        @Override public Editable getEditable() {
            return mirror;
        }

        @Override public boolean beginBatchEdit() {
            if (isStale()) return false;
            ++batchDepth;
            return true;
        }

        @Override public boolean endBatchEdit() {
            if (isStale()) return false;
            if (batchDepth > 0 && --batchDepth == 0) sync();
            return batchDepth > 0;
        }

        @Override public boolean commitText(CharSequence text, int newCursorPosition) {
            if (isStale()) return false;
            beginBatchEdit();
            super.commitText(text, newCursorPosition);
            endBatchEdit();
            return true;
        }

        @Override public boolean setComposingText(CharSequence text, int newCursorPosition) {
            if (isStale()) return false;
            beginBatchEdit();
            super.setComposingText(text, newCursorPosition);
            endBatchEdit();
            return true;
        }

        @Override public boolean setComposingRegion(int start, int end) {
            if (isStale()) return false;
            beginBatchEdit();
            super.setComposingRegion(start, end);
            endBatchEdit();
            return true;
        }

        @Override public boolean finishComposingText() {
            if (isStale()) return false;
            beginBatchEdit();
            super.finishComposingText();
            endBatchEdit();
            return true;
        }

        @Override public boolean setSelection(int start, int end) {
            if (isStale()) return false;
            beginBatchEdit();
            super.setSelection(start, end);
            endBatchEdit();
            return true;
        }

        @Override public boolean deleteSurroundingText(int before, int after) {
            if (isStale()) return false;
            int available = Math.min(Selection.getSelectionStart(mirror), Selection.getSelectionEnd(mirror));
            // Text from before the keyboard opened is the engine's alone.
            int unseen = Math.min(before - Math.max(available, 0), MAX_UNSEEN_DELETE);
            beginBatchEdit();
            super.deleteSurroundingText(before, after);
            endBatchEdit();
            for (int i = 0; i < unseen; ++i) nativeKey(field, KeyEvent.KEYCODE_DEL);
            return true;
        }

        @Override public boolean deleteSurroundingTextInCodePoints(int before, int after) {
            if (isStale()) return false;
            int available = Math.min(Selection.getSelectionStart(mirror), Selection.getSelectionEnd(mirror));
            int unseen = Math.min(before - characters(mirror.toString(), 0, Math.max(available, 0)), MAX_UNSEEN_DELETE);
            beginBatchEdit();
            super.deleteSurroundingTextInCodePoints(before - Math.max(unseen, 0), after);
            endBatchEdit();
            for (int i = 0; i < unseen; ++i) nativeKey(field, KeyEvent.KEYCODE_DEL);
            return true;
        }

        // Some keys of the on-screen keyboard are sent as if from a real one.
        @Override public boolean sendKeyEvent(KeyEvent event) {
            if (isStale()) return false;
            // The characters already have Shift in them.
            if (event.getAction() != KeyEvent.ACTION_DOWN || KeyEvent.isModifierKey(event.getKeyCode())) return true;
            int start = Math.min(Selection.getSelectionStart(mirror), Selection.getSelectionEnd(mirror));
            int end = Math.max(Selection.getSelectionStart(mirror), Selection.getSelectionEnd(mirror));
            switch (event.getKeyCode()) {
                case KeyEvent.KEYCODE_DEL:
                    if (start == end) return deleteSurroundingTextInCodePoints(1, 0);
                    return commitText("", 1);
                case KeyEvent.KEYCODE_ENTER:
                case KeyEvent.KEYCODE_NUMPAD_ENTER:
                    if (multiline) return commitText("\n", 1);
                    return performEditorAction(EditorInfo.IME_ACTION_DONE);
                default:
                    break;
            }
            int character = event.getUnicodeChar();
            if (character >= 0x20 && (character & KeyCharacterMap.COMBINING_ACCENT) == 0) {
                return commitText(new String(Character.toChars(character)), 1);
            }
            // Such as the arrows. The cursor is then somewhere the copy doesn't know.
            finishComposingText();
            nativeKey(field, event.getKeyCode());
            // Not a new connection: keys that follow right away would be lost.
            forget();
            manager.updateSelection(TextInput.this, 0, 0, -1, -1);
            return true;
        }

        @Override public boolean performEditorAction(int action) {
            if (isStale()) return false;
            finishComposingText();
            nativeKey(field, KeyEvent.KEYCODE_ENTER);
            return true;
        }

        @Override public ExtractedText getExtractedText(ExtractedTextRequest request, int flags) {
            if (isStale()) return null;
            ExtractedText extracted = new ExtractedText();
            extracted.text = mirror.toString();
            extracted.partialStartOffset = -1;
            extracted.partialEndOffset = -1;
            extracted.selectionStart = Math.max(0, Selection.getSelectionStart(mirror));
            extracted.selectionEnd = Math.max(0, Selection.getSelectionEnd(mirror));
            return extracted;
        }
    }
    //END Keyboard connection
}
