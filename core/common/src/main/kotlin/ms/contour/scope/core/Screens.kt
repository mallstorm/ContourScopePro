package ms.contour.scope.core

import android.content.Context
import android.content.Intent

/**
 * Адрес экрана инструментов. Экраны и сервисы открывают его, не завися от оболочки приложения.
 * Существование класса проверяет ArchitectureTest.
 */
object Screens {
    const val TOOL_ACTIVITY = "ms.contour.scope.ui.ToolActivity"

    const val WEB_CLIENT = "ms.contour.scope.WebClientActivity"

    const val SHELL = "ms.contour.scope.ui.ShellActivity"

    fun shell(context: Context): Intent = Intent().setClassName(context, SHELL)

    fun webClient(context: Context): Intent = Intent().setClassName(context, WEB_CLIENT)

    @JvmStatic fun tool(context: Context): Intent = Intent().setClassName(context, TOOL_ACTIVITY)
}
