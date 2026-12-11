import os
from PIL import Image

input_folder = "Output"
images = []
print("Lade Bilder aus dem 'Output'-Ordner...")

for i in range(1, 400):
	filename = f"{i:04d}.png"
	filepath = os.path.join(input_folder, filename)
	if os.path.exists(filepath):
		images.append(Image.open(filepath))

if images:
	# Als animiertes GIF speichern
	images[0].save(
		"rotation_test.gif",
		save_all=True,
		append_images=images[1:],
		duration=40,  # Millisekunden pro Bild
		loop=0,  # Endlosschleife
	)
	print("Fertig! Die Datei 'rotation_test.gif' wurde erstellt.")
else:
	print("Keine Bilder im Ordner 'Output' gefunden!")

input("Drücke Enter zum Beenden...")