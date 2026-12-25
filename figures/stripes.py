"""Stripe coordinates in physical points, with y increasing downwards."""
SPACING = 4.6

def segments(x, y, w, h, fill):
    color = {'#ADD9D3': '#569E96', '#B9CEED': '#688DC2', '#F1BFA6': '#C7805B'}[fill]
    offset = SPACING / 2 - h
    while offset < w:
        left, right = max(0, offset), min(w, offset + h)
        if right > left:
            base = y + h + offset
            yield x + left, base - left, x + right, base - right, color
        offset += SPACING
