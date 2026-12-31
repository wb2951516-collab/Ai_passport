from PIL import Image

img = Image.open("weather_strip.png")
img.resize((img.width * 3, img.height * 3), Image.NEAREST).save("weather_strip_3x.png")
print("ok")
