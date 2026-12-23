from PIL import Image, ImageDraw
i=Image.new("RGBA",(256,256),(0,0,0,0));d=ImageDraw.Draw(i)
d.rounded_rectangle((8,8,248,248),48,fill="#1f2937");d.rounded_rectangle((36,24,220,204),32,fill="#f3f4f6")
d.rectangle((68,102,150,126),fill="#0f766e");d.polygon([(140,68),(192,114),(140,160)],fill="#0f766e")
i.save("app.ico",sizes=[(s,s) for s in(16,20,24,32,48,64,256)])
