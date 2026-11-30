.pragma library

// Mixed Hebrew and English in one turn reads right only when each run of
// sentences gets its own direction. Splits text into runs of sentences
// that share a direction: [{ text, rtl }].

// true for right-to-left, false for left-to-right, null with no letters.
function direction(text) {
  for (var i = 0; i < text.length; i++) {
    var v = text.charCodeAt(i)
    if ((v >= 0x0590 && v <= 0x08ff) || (v >= 0xfb1d && v <= 0xfdff) || (v >= 0xfe70 && v <= 0xfeff)) return true
    if ((v >= 0x41 && v <= 0x5a) || (v >= 0x61 && v <= 0x7a) || (v >= 0xc0 && v <= 0x24f) || (v >= 0x370 && v <= 0x4ff)) return false
  }
  return null
}

function sentences(text) {
  return String(text).split(/(?<=[.?!…])\s+/).filter(function(s) { return s !== "" })
}

function runs(text) {
  var out = []
  var parts = sentences(text)
  for (var i = 0; i < parts.length; i++) {
    var d = direction(parts[i])
    var last = out.length ? out[out.length - 1] : null
    // A sentence with no letters (a number, "OK?") stays with its neighbour.
    if (last && (d === null || d === last.rtl)) last.text += " " + parts[i]
    else out.push({ text: parts[i], rtl: d === true })
  }
  return out
}

function clock(seconds) {
  var s = Math.max(0, Math.floor(seconds))
  var h = Math.floor(s / 3600), m = Math.floor(s % 3600 / 60), r = s % 60
  var pad = function(n) { return (n < 10 ? "0" : "") + n }
  return h ? h + ":" + pad(m) + ":" + pad(r) : m + ":" + pad(r)
}
