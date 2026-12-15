# 生成多尺寸 ICO：深色圆角底 + 白色闪电（快捷键/极速的含义）
import sys
from PIL import Image, ImageDraw

def draw(size):
    S = 256
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((8, 8, S - 8, S - 8), radius=52, fill=(24, 98, 214, 255))
    # 顶部高光
    d.rounded_rectangle((8, 8, S - 8, S // 2), radius=52, fill=(38, 120, 236, 255))
    d.rectangle((8, 70, S - 8, S // 2), fill=(38, 120, 236, 255))
    # 闪电
    bolt = [(150, 34), (74, 140), (122, 140), (100, 222), (184, 110), (134, 110)]
    d.polygon(bolt, fill=(255, 255, 255, 255))
    return img.resize((size, size), Image.LANCZOS)

sizes = [16, 20, 24, 32, 40, 48, 64, 128, 256]
imgs = [draw(s) for s in sizes]
imgs[-1].save(sys.argv[1], format="ICO", sizes=[(s, s) for s in sizes], append_images=imgs[:-1])
print("icon ok")
