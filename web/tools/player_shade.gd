# Godot half of player.py: runs the character's own shader over the maps player_model.py baked,
# one texel at a time, and writes its base colour as shade_<material>_<body or gear>.png.
#
# godot --path <project with the shader and its textures> --script player_shade.gd -- <work folder>
extends SceneTree

const SIZE := 2048
const MAPS := 7


func _initialize() -> void:
	var work := OS.get_cmdline_user_args()[0]
	var view := SubViewport.new()
	view.size = Vector2i(SIZE, SIZE)
	view.transparent_bg = true
	view.render_target_update_mode = SubViewport.UPDATE_ALWAYS
	var sheet := ColorRect.new()
	sheet.size = Vector2(SIZE, SIZE)
	view.add_child(sheet)
	root.add_child(view)
	for kind in ["body", "gear"]:
		var material := ShaderMaterial.new()
		material.shader = load("res://%s.gdshader" % kind)
		material.set_shader_parameter("uUvMaps", 1.0)
		for file in DirAccess.get_files_at("res://textures"):
			var image := Image.load_from_file(ProjectSettings.globalize_path("res://textures/" + file))
			image.generate_mipmaps()
			var name := file.get_basename().replace("mob_atlas", "atlas")
			material.set_shader_parameter("t_" + name, ImageTexture.create_from_image(image))
		sheet.material = material
		for slot in 4:
			for k in MAPS:
				var bytes := FileAccess.get_file_as_bytes("%s/bake_%d_%d.f32" % [work, slot, k])
				var map := Image.create_from_data(SIZE, SIZE, false, Image.FORMAT_RGBF, bytes)
				material.set_shader_parameter("map%d" % k, ImageTexture.create_from_image(map))
			for frame in 4:
				await process_frame
			view.get_texture().get_image().save_png("%s/shade_%d_%s.png" % [work, slot, kind])
	quit()
