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

// Cursor-like chrome: black, dark grey, white. No gold / teal.
private val Black = Color(0xFF0A0A0A)
private val Ink = Color(0xFF141414)
private val Card = Color(0xFF1C1C1C)
private val Track = Color(0xFF262626)
private val Raised = Color(0xFF333333)
private val Border = Color(0xFF3D3D3D)
private val Foam = Color(0xFFFFFFFF)
private val Muted = Color(0xFF8B8B8B)

private val DarkColors = darkColorScheme(
    primary = Foam,
    onPrimary = Black,
    primaryContainer = Raised,
    onPrimaryContainer = Foam,
    secondary = Foam,
    onSecondary = Black,
    secondaryContainer = Raised,
    onSecondaryContainer = Foam,
    background = Ink,
    onBackground = Foam,
    surface = Card,
    onSurface = Foam,
    surfaceVariant = Track,
    onSurfaceVariant = Muted,
    surfaceTint = Color.Transparent,
    surfaceContainerLowest = Black,
    surfaceContainerLow = Color(0xFF181818),
    surfaceContainer = Track,
    surfaceContainerHigh = Raised,
    surfaceContainerHighest = Color(0xFF404040),
    outline = Border,
    outlineVariant = Track,
)

private val LightColors = lightColorScheme(
    primary = Black,
    onPrimary = Foam,
    primaryContainer = Color(0xFFE8E8E8),
    onPrimaryContainer = Black,
    secondary = Black,
    onSecondary = Foam,
    secondaryContainer = Color(0xFFE8E8E8),
    onSecondaryContainer = Black,
    background = Color(0xFFF5F5F5),
    onBackground = Black,
    surface = Foam,
    onSurface = Black,
    surfaceVariant = Color(0xFFEBEBEB),
    onSurfaceVariant = Color(0xFF5C5C5C),
    surfaceTint = Color.Transparent,
    surfaceContainer = Color(0xFFEBEBEB),
    surfaceContainerHigh = Color(0xFFE0E0E0),
    outline = Color(0xFFD0D0D0),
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
