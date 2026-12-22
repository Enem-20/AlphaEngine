# PS1 preparation remains owned by the existing platform preset.
function(alpha_resolve_ps1 available_out root_out)
    set(${available_out} TRUE PARENT_SCOPE)
    set(${root_out} "" PARENT_SCOPE)
endfunction()
alpha_register_resolver(PS1 alpha_resolve_ps1)

alpha_register_resolver(ps1-mipsel alpha_resolve_ps1)
