# Platforms declare direct membership in Platform.cmake. Declare parents
# here to share families across presets, including families without targets.
alpha_register_group(NAME desktop)
alpha_register_group(NAME consoles)
alpha_register_group(NAME playstation GROUPS consoles)
alpha_register_group(NAME xbox GROUPS consoles)
