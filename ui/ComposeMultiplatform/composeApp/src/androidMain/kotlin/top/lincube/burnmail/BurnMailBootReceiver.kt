package top.lincube.burnmail

import android.content.BroadcastReceiver
import android.content.Context
import android.content.Intent
import top.lincube.burnmail.core.AndroidPlatformHost
import top.lincube.burnmail.core.PlatformServices

/**
 * Restores BurnMail's background IMAP IDLE foreground service after device reboot
 * or app upgrade (when keep-alive is enabled and at least one account is configured).
 */
class BurnMailBootReceiver : BroadcastReceiver() {
    override fun onReceive(context: Context, intent: Intent?) {
        val act = intent?.action ?: return
        if (act != Intent.ACTION_BOOT_COMPLETED && act != Intent.ACTION_MY_PACKAGE_REPLACED) return

        AndroidPlatformHost.init(context.applicationContext)
        val settings = PlatformServices.loadSettings()
        val accounts = PlatformServices.loadAccounts()
        if (settings.keepAliveEnabled && accounts.isNotEmpty()) {
            BurnMailIdleService.start(
                context.applicationContext,
                "Listening on ${accounts.size} account(s) · IMAP IDLE"
            )
        }
    }
}
