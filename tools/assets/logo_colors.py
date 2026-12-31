from PIL import Image
from collections import Counter

img = Image.open(r"C:\Users\96258\.zcode\cli\image-cache\sess_f6b53a06-e72b-4038-82cc-c701b58174f4\image-7a19f19ae396543fdd7b042e1dffa746.png").convert("RGB")
w, h = img.size
print("logo size:", w, h)

# 统计全图主色(排除近白背景)
counts = Counter()
for y in range(0, h, 2):
    for x in range(0, w, 2):
        r, g, b = img.getpixel((x, y))
        if r + g + b < 700:  # 非近白
            counts[(r // 16 * 16, g // 16 * 16, b // 16 * 16)] += 1

for color, n in counts.most_common(8):
    print(f"#{color[0]:02X}{color[1]:02X}{color[2]:02X}  x{n}")
