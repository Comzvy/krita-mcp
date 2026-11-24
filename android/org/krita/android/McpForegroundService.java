package org.krita.android;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;
import android.util.Log;

public class McpForegroundService extends Service {
    private static final String TAG = "KritaPhoneMCP";
    private static final String CHANNEL_ID = "krita_mcp_channel";
    private static final int NOTIF_ID = 9876;

    public static final String ACTION_START = "org.krita.android.action.START_MCP_FGS";
    public static final String ACTION_STOP = "org.krita.android.action.STOP_MCP_FGS";
    public static final String EXTRA_PORT = "port";

    private static volatile boolean sRunning = false;
    private static PowerManager.WakeLock sWakeLock = null;

    public static boolean isRunning() {
        return sRunning;
    }

    public static synchronized void touchWakeLock(Context ctx, long durationMs) {
        if (ctx == null || durationMs <= 0) return;
        try {
            if (sWakeLock == null) {
                Context appCtx = ctx.getApplicationContext();
                if (appCtx == null) appCtx = ctx;
                PowerManager pm = (PowerManager) appCtx.getSystemService(Context.POWER_SERVICE);
                if (pm != null) {
                    sWakeLock = pm.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "org.krita:KritaMcpBridge");
                    sWakeLock.setReferenceCounted(false);
                }
            }
            if (sWakeLock != null) {
                sWakeLock.acquire(durationMs);
            }
        } catch (Throwable t) {
            Log.w(TAG, "touchWakeLock failed: " + t.getMessage());
        }
    }

    public static synchronized void releaseWakeLock() {
        try {
            if (sWakeLock != null && sWakeLock.isHeld()) {
                sWakeLock.release();
            }
        } catch (Throwable t) {
            Log.w(TAG, "releaseWakeLock failed: " + t.getMessage());
        }
    }

    public static void ensureStarted(Context ctx, int port) {
        if (ctx == null) return;
        try {
            Context appCtx = ctx.getApplicationContext();
            if (appCtx == null) appCtx = ctx;
            Intent intent = new Intent(appCtx, McpForegroundService.class);
            intent.setAction(ACTION_START);
            intent.putExtra(EXTRA_PORT, port);
            if (Build.VERSION.SDK_INT >= 26) {
                appCtx.startForegroundService(intent);
            } else {
                appCtx.startService(intent);
            }
            Log.i(TAG, "Requested McpForegroundService start (port=" + port + ")");
        } catch (Throwable t) {
            Log.e(TAG, "ensureStarted failed: " + t.getMessage(), t);
        }
    }

    public static void requestStop(Context ctx) {
        if (ctx == null) return;
        try {
            Context appCtx = ctx.getApplicationContext();
            if (appCtx == null) appCtx = ctx;
            appCtx.stopService(new Intent(appCtx, McpForegroundService.class));
            Log.i(TAG, "Requested McpForegroundService stop");
        } catch (Throwable t) {
            Log.e(TAG, "requestStop failed: " + t.getMessage(), t);
        }
    }

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        if (intent != null && ACTION_STOP.equals(intent.getAction())) {
            sRunning = false;
            releaseWakeLock();
            if (Build.VERSION.SDK_INT >= 24) {
                stopForeground(STOP_FOREGROUND_REMOVE);
            } else {
                stopForeground(true);
            }
            stopSelf();
            Log.i(TAG, "McpForegroundService stopped via action");
            return START_NOT_STICKY;
        }

        int port = (intent != null) ? intent.getIntExtra(EXTRA_PORT, 9876) : 9876;

        if (Build.VERSION.SDK_INT >= 26) {
            NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
            if (nm != null) {
                NotificationChannel ch = new NotificationChannel(
                    CHANNEL_ID,
                    "Krita MCP Bridge",
                    NotificationManager.IMPORTANCE_LOW
                );
                ch.setDescription("Keeps Krita MCP TCP bridge active in the background");
                ch.setShowBadge(false);
                nm.createNotificationChannel(ch);
            }
        }

        int piFlags = PendingIntent.FLAG_UPDATE_CURRENT;
        if (Build.VERSION.SDK_INT >= 23) {
            piFlags |= PendingIntent.FLAG_IMMUTABLE;
        }

        Intent openIntent = new Intent();
        openIntent.setClassName(this, "org.krita.android.MainActivity");
        openIntent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_CLEAR_TOP);
        PendingIntent openPi = PendingIntent.getActivity(this, 0, openIntent, piFlags);

        Intent stopIntent = new Intent(this, McpForegroundService.class);
        stopIntent.setAction(ACTION_STOP);
        PendingIntent stopPi = PendingIntent.getService(this, 1, stopIntent, piFlags);

        Notification.Builder builder = (Build.VERSION.SDK_INT >= 26)
            ? new Notification.Builder(this, CHANNEL_ID)
            : new Notification.Builder(this);

        builder.setSmallIcon(android.R.drawable.ic_menu_edit)
            .setContentTitle("Krita MCP Active")
            .setContentText("Antigravity bridge listening on 127.0.0.1:" + port)
            .setOngoing(true)
            .setContentIntent(openPi)
            .addAction(android.R.drawable.ic_menu_close_clear_cancel, "Stop", stopPi);

        Notification notif = builder.build();

        if (Build.VERSION.SDK_INT >= 34) {
            startForeground(NOTIF_ID, notif, ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
        } else {
            startForeground(NOTIF_ID, notif);
        }

        sRunning = true;
        touchWakeLock(this, 600000L);
        Log.i(TAG, "McpForegroundService started in foreground (specialUse, port=" + port + ")");
        return START_NOT_STICKY;
    }

    @Override
    public void onTaskRemoved(Intent rootIntent) {
        sRunning = false;
        releaseWakeLock();
        if (Build.VERSION.SDK_INT >= 24) {
            stopForeground(STOP_FOREGROUND_REMOVE);
        } else {
            stopForeground(true);
        }
        stopSelf();
        super.onTaskRemoved(rootIntent);
    }

    @Override
    public void onDestroy() {
        sRunning = false;
        releaseWakeLock();
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}
