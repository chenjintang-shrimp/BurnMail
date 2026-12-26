package top.lincube.burnmail

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.os.Build
import top.lincube.burnmail.cmp.R
import java.util.concurrent.atomic.AtomicInteger

object BurnMailNotifications {
    const val CHANNEL_SERVICE = "burnmail_idle_service"
    const val CHANNEL_NEW_MAIL = "burnmail_new_mail"
    const val SERVICE_NOTIFICATION_ID = 1001

    private val mailNotifCounter = AtomicInteger(2000)

    fun ensureChannels(context: Context) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.O) return
        val nm = context.getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager ?: return

        val serviceChannel = NotificationChannel(
            CHANNEL_SERVICE,
            "Background Mail Sync (IMAP IDLE)",
            NotificationManager.IMPORTANCE_LOW
        ).apply {
            description = "Keeps IMAP IDLE connected so new emails arrive immediately."
            setShowBadge(false)
            enableLights(false)
            enableVibration(false)
        }

        val mailChannel = NotificationChannel(
            CHANNEL_NEW_MAIL,
            "New Mail",
            NotificationManager.IMPORTANCE_HIGH
        ).apply {
            description = "Instant alerts when new emails arrive."
            setShowBadge(true)
            enableLights(true)
            enableVibration(true)
        }

        nm.createNotificationChannel(serviceChannel)
        nm.createNotificationChannel(mailChannel)
    }

    private fun openAppPendingIntent(context: Context): PendingIntent {
        val intent = Intent(context, MainActivity::class.java).apply {
            flags = Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP
        }
        val flags = PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        return PendingIntent.getActivity(context, 0, intent, flags)
    }

    fun buildServiceNotification(context: Context, statusDetail: String): Notification {
        ensureChannels(context)
        val syncIntent = Intent(context, BurnMailIdleService::class.java).apply {
            action = BurnMailIdleService.ACTION_SYNC_NOW
        }
        val syncPi = PendingIntent.getService(
            context,
            101,
            syncIntent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )

        val stopIntent = Intent(context, BurnMailIdleService::class.java).apply {
            action = BurnMailIdleService.ACTION_STOP
        }
        val stopPi = PendingIntent.getService(
            context,
            102,
            stopIntent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        )

        val builder = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            Notification.Builder(context, CHANNEL_SERVICE)
        } else {
            @Suppress("DEPRECATION")
            Notification.Builder(context)
        }

        builder
            .setSmallIcon(R.drawable.ic_launcher_monochrome)
            .setContentTitle("BurnMail · IMAP IDLE Active")
            .setContentText(statusDetail.ifBlank { "Connected for instant mail" })
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setCategory(Notification.CATEGORY_SERVICE)
            .setContentIntent(openAppPendingIntent(context))
            .addAction(
                Notification.Action.Builder(null, "Sync Now", syncPi).build()
            )
            .addAction(
                Notification.Action.Builder(null, "Stop", stopPi).build()
            )

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            builder.setForegroundServiceBehavior(Notification.FOREGROUND_SERVICE_IMMEDIATE)
        }

        return builder.build()
    }

    fun showMailNotification(context: Context, title: String, body: String) {
        ensureChannels(context)
        val nm = context.getSystemService(Context.NOTIFICATION_SERVICE) as? NotificationManager ?: return

        val builder = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            Notification.Builder(context, CHANNEL_NEW_MAIL)
        } else {
            @Suppress("DEPRECATION")
            Notification.Builder(context)
        }

        val notif = builder
            .setSmallIcon(R.drawable.ic_launcher_monochrome)
            .setContentTitle(title.ifBlank { "New Mail in BurnMail" })
            .setContentText(body)
            .setStyle(Notification.BigTextStyle().bigText(body))
            .setAutoCancel(true)
            .setCategory(Notification.CATEGORY_EMAIL)
            .setContentIntent(openAppPendingIntent(context))
            .build()

        runCatching {
            nm.notify(mailNotifCounter.incrementAndGet(), notif)
        }
    }
}
