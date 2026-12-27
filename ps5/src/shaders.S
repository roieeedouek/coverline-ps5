#if defined(__linux__)
    .section .note.GNU-stack,"",@progbits
#endif
    .section .rodata,"a"
    .global spv_mesh_vert, spv_mesh_vert_end
    .balign 16
spv_mesh_vert: .incbin "build/spv/mesh.vert.spv"
spv_mesh_vert_end:
    .global spv_mesh_frag, spv_mesh_frag_end
    .balign 16
spv_mesh_frag: .incbin "build/spv/mesh.frag.spv"
spv_mesh_frag_end:
    .global spv_full_vert, spv_full_vert_end
    .balign 16
spv_full_vert: .incbin "build/spv/full.vert.spv"
spv_full_vert_end:
    .global spv_ao_comp, spv_ao_comp_end
    .balign 16
spv_ao_comp: .incbin "build/spv/ao.comp.spv"
spv_ao_comp_end:
    .global spv_light_comp, spv_light_comp_end
    .balign 16
spv_light_comp: .incbin "build/spv/light.comp.spv"
spv_light_comp_end:
    .global spv_sprite_vert, spv_sprite_vert_end
    .balign 16
spv_sprite_vert: .incbin "build/spv/sprite.vert.spv"
spv_sprite_vert_end:
    .global spv_sprite_frag, spv_sprite_frag_end
    .balign 16
spv_sprite_frag: .incbin "build/spv/sprite.frag.spv"
spv_sprite_frag_end:
    .global spv_decal_vert, spv_decal_vert_end
    .balign 16
spv_decal_vert: .incbin "build/spv/decal.vert.spv"
spv_decal_vert_end:
    .global spv_decal_frag, spv_decal_frag_end
    .balign 16
spv_decal_frag: .incbin "build/spv/decal.frag.spv"
spv_decal_frag_end:
    .global spv_taa_comp, spv_taa_comp_end
    .balign 16
spv_taa_comp: .incbin "build/spv/taa.comp.spv"
spv_taa_comp_end:
    .global spv_bloom_comp, spv_bloom_comp_end
    .balign 16
spv_bloom_comp: .incbin "build/spv/bloom.comp.spv"
spv_bloom_comp_end:
    .global spv_post_frag, spv_post_frag_end
    .balign 16
spv_post_frag: .incbin "build/spv/post.frag.spv"
spv_post_frag_end:
    .global spv_ui_vert, spv_ui_vert_end
    .balign 16
spv_ui_vert: .incbin "build/spv/ui.vert.spv"
spv_ui_vert_end:
    .global spv_ui_frag, spv_ui_frag_end
    .balign 16
spv_ui_frag: .incbin "build/spv/ui.frag.spv"
spv_ui_frag_end:
    .global spv_shadow_frag, spv_shadow_frag_end
    .balign 16
spv_shadow_frag: .incbin "build/spv/shadow.frag.spv"
spv_shadow_frag_end:
