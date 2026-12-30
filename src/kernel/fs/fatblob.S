#ifdef OSLAB_FAT
.section .rodata.fat,"a",@progbits
.balign 8
.global fat_disk_begin, fat_disk_end
fat_disk_begin:
.incbin FAT_IMAGE
fat_disk_end:
#endif
