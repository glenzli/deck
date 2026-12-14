.pragma library

// The persisted CardTemplate palette admits up to 32 distinct source replacements.
var replacementLimit = 32

function normalize(value) {
    const hex = String(value || "").trim().replace(/^#/, "")
    return /^[0-9a-f]{6}$/i.test(hex) ? "#" + hex.toUpperCase() : ""
}

function colorToHex(value) {
    const channel = number => Math.round(number * 255).toString(16).padStart(2, "0")
    return ("#" + channel(value.r) + channel(value.g) + channel(value.b)).toUpperCase()
}

function tone(hex) {
    const red = parseInt(hex.slice(1, 3), 16) / 255
    const green = parseInt(hex.slice(3, 5), 16) / 255
    const blue = parseInt(hex.slice(5, 7), 16) / 255
    const high = Math.max(red, green, blue)
    const low = Math.min(red, green, blue)
    const lightness = (high + low) / 2
    const chroma = high - low
    if (chroma === 0) return { hue: 0, saturation: 0, lightness, chroma }

    let segment = (green - blue) / chroma
    if (high === green) segment = (blue - red) / chroma + 2
    else if (high === blue) segment = (red - green) / chroma + 4
    return {
        hue: (segment + 6) % 6 / 6,
        saturation: chroma / (1 - Math.abs(2 * lightness - 1)),
        lightness, chroma
    }
}

function accentSource(colors) {
    let accent = ""
    let chroma = -1
    let distanceFromMidtone = 1
    for (const color of colors) {
        const source = tone(color)
        const distance = Math.abs(source.lightness - 0.5)
        if (source.chroma > chroma || (source.chroma === chroma && distance < distanceFromMidtone)) {
            accent = color
            chroma = source.chroma
            distanceFromMidtone = distance
        }
    }
    return accent
}

function effectiveColor(palette, source) {
    return normalize(palette && palette[source]) || source
}

function paleTone(value) {
    return value.lightness >= 0.76 && value.lightness < 0.96 && value.chroma <= 0.12
}

function accentVariant(value, source) {
    const hueDistance = Math.abs(value.hue - source.hue)
    return source.chroma >= 0.12 && value.chroma >= 0.12 && value.lightness >= 0.28
        && Math.min(hueDistance, 1 - hueDistance) <= 1 / 12
}

function relatedSources(colors, accent) {
    if (!accent) return []
    const source = tone(accent)
    return [accent].concat(colors.filter(color => {
        if (color === accent) return false
        const value = tone(color)
        return paleTone(value) || accentVariant(value, source)
    }))
}

function generate(colors, accent, hex, previous) {
    const next = Object.assign({}, previous)
    const additions = []
    const source = tone(accent)
    const theme = tone(hex)
    for (const key of relatedSources(colors, accent)) {
        const value = tone(key)
        let replacement = hex
        if (key !== accent) {
            // Keep the lightness of pale panels and rules, with only a hint of the theme hue.
            const pale = paleTone(value)
            const lightness = pale ? value.lightness
                : Math.max(0.13, Math.min(0.94, theme.lightness + value.lightness - source.lightness))
            const saturation = pale ? Math.min(0.24, theme.saturation * 0.38)
                : Math.min(1, theme.saturation * value.saturation / source.saturation)
            replacement = colorToHex(Qt.hsla(theme.hue, saturation, lightness, 1))
        }
        if (replacement === key) delete next[key]
        else if (Object.prototype.hasOwnProperty.call(next, key)) next[key] = replacement
        else additions.push({ key, replacement })
    }
    let remaining = replacementLimit - Object.keys(next).length
    for (const addition of additions) {
        if (remaining <= 0) {
            if (addition.key === accent) return null
            break
        }
        next[addition.key] = addition.replacement
        remaining -= 1
    }
    return next
}
