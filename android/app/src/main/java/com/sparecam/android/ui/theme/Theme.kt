package com.sparecam.android.ui.theme

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.MotionScheme
import androidx.compose.material3.Shapes
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp

private val Gold = Color(0xFFE8B86A)
private val OnGold = Color(0xFF2A1C08)
private val Ink = Color(0xFF121210)
private val Card = Color(0xFF1C1C19)
private val Foam = Color(0xFFF4F1EA)
private val Muted = Color(0xFFA39E94)
private val Track = Color(0xFF2A2A26)
private val Raised = Color(0xFF3A3934)

private val DarkColors = darkColorScheme(
    primary = Gold,
    onPrimary = OnGold,
    primaryContainer = Raised,
    onPrimaryContainer = Foam,
    secondary = Gold,
    onSecondary = OnGold,
    secondaryContainer = Raised,
    onSecondaryContainer = Foam,
    background = Ink,
    onBackground = Foam,
    surface = Card,
    onSurface = Foam,
    surfaceVariant = Track,
    onSurfaceVariant = Muted,
    surfaceTint = Color.Transparent,
    surfaceContainerLowest = Ink,
    surfaceContainerLow = Color(0xFF161614),
    surfaceContainer = Track,
    surfaceContainerHigh = Raised,
    surfaceContainerHighest = Color(0xFF45433D),
    outline = Color(0xFF3E3C36),
    outlineVariant = Track,
)

private val LightColors = lightColorScheme(
    primary = Gold,
    onPrimary = OnGold,
    primaryContainer = Color(0xFFE4DDD0),
    onPrimaryContainer = Color(0xFF1C1C19),
    secondary = Gold,
    onSecondary = OnGold,
    secondaryContainer = Color(0xFFE4DDD0),
    onSecondaryContainer = Color(0xFF1C1C19),
    background = Foam,
    onBackground = Color(0xFF1C1C19),
    surface = Color(0xFFFFFCF7),
    onSurface = Color(0xFF1C1C19),
    surfaceVariant = Color(0xFFECE7DE),
    onSurfaceVariant = Color(0xFF5E584F),
    surfaceTint = Color.Transparent,
    surfaceContainer = Color(0xFFECE7DE),
    surfaceContainerHigh = Color(0xFFE4DDD0),
    outline = Color(0xFFD4CDC0),
)

private val ExpressiveShapes = Shapes(
    extraSmall = RoundedCornerShape(10.dp),
    small = RoundedCornerShape(14.dp),
    medium = RoundedCornerShape(18.dp),
    large = RoundedCornerShape(28.dp),
    extraLarge = RoundedCornerShape(36.dp),
)

@Composable
fun SpareCamTheme(content: @Composable () -> Unit) {
    val colors = if (isSystemInDarkTheme()) DarkColors else LightColors
    MaterialTheme(
        colorScheme = colors,
        motionScheme = MotionScheme.expressive(),
        shapes = ExpressiveShapes,
        content = content,
    )
}
