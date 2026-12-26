package top.lincube.burnmail

import android.app.NotificationManager
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import top.lincube.burnmail.core.AndroidPlatformHost

/**
 * Typed Android Foreground Service (`foregroundServiceType="dataSync"`) that keeps the
 * BurnMail process and RFC 2177 IMAP IDLE connections alive in the background across
 * Android 13–16 (with full Android 15/16 `onTimeout` compliance).
 */
class BurnMailIdleService : Service() {

    override fun onCreate() {
        super.onCreate()
        AndroidPlatformHost.init(applicationContext)
        BurnMailNotifications.ensureChannels(this)
    }

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_STOP -> {
                isRunning = false
                stopForegroundCompat()
                stopSelf()
                return START_NOT_STICKY
            }
            ACTION_SYNC_NOW -> {
                AndroidPlatformHost.onSyncNowRequested?.invoke()
                updateNotification("Syncing mailboxes...")
                return START_STICKY
            }
            ACTION_UPDATE_STATUS -> {
                val status = intent.getStringExtra(EXTRA_STATUS) ?: "Connected for instant mail"
                if (isRunning) {
                    updateNotification(status)
                    return START_STICKY
                }
                startForegroundWithType(status)
                isRunning = true
                return START_STICKY
            }
            else -> {
                val status = intent?.getStringExtra(EXTRA_STATUS) ?: "Connected for instant mail"
                startForegroundWithType(status)
                isRunning = true
                return START_STICKY
            }
        }
    }

    override fun onTimeout(startId: Int, fgsType: Int) {
        // Android 15/16 dataSync foreground service timeout compliance: stop cleanly
        // so the system never raises ForegroundServiceDidNotStopInTimeException.
        isRunning = false
        stopForegroundCompat()
        stopSelf(startId)
    }

    override fun onDestroy() {
        isRunning = false
        super.onDestroy()
    }

    override fun onBind(intent: Intent?): IBinder? = null

    private fun startForegroundWithType(statusDetail: String) {
        val notification = BurnMailNotifications.buildServiceNotification(this, statusDetail)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            startForeground(
                BurnMailNotifications.SERVICE_NOTIFICATION_ID,
                notification,
                ServiceInfo.FOREGROUND_SERVICE_TYPE_DATA_SYNC
            )
        } else {
            startForeground(BurnMailNotifications.SERVICE_NOTIFICATION_ID, notification)
        }
    }

    private fun updateNotification(statusDetail: String) {
        val nm = getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager ?: return
        val notification = BurnMailNotifications.buildServiceNotification(this, statusDetail)
        runCatching {
            nm.notify(BurnMailNotifications.SERVICE_NOTIFICATION_ID, notification)
        }
    }

    private fun stopForegroundCompat() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
            stopForeground(STOP_FOREGROUND_REMOVE)
        } else {
            @Suppress("DEPRECATION")
            stopForeground(true)
        }
    }

    companion object {
        const val ACTION_START = "top.lincube.burnmail.action.IDLE_START"
        const val ACTION_UPDATE_STATUS = "top.lincube.burnmail.action.IDLE_UPDATE"
        const val ACTION_SYNC_NOW = "top.lincube.burnmail.action.IDLE_SYNC"
        const val ACTION_STOP = "top.lincube.burnmail.action.IDLE_STOP"
        const val EXTRA_STATUS = "status_detail"

        @Volatile
        var isRunning: Boolean = false
            private set

        fun start(context: Context, statusDetail: String) {
            val intent = Intent(context, BurnMailIdleService::class.java).apply {
                action = if (isRunning) ACTION_UPDATE_STATUS else ACTION_START
                putExtra(EXTRA_STATUS, statusDetail)
            }
            runCatching {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                    context.startForegroundService(intent)
                } else {
                    context.startService(intent)
                }
            }
        }

        fun stop(context: Context) {
            if (!isRunning) return
            val intent = Intent(context, BurnMailIdleService::class.java).apply {
                action = ACTION_STOP
            }
            runCatching {
                context.startService(intent)
            }
        }
    }
}
