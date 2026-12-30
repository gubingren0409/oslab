/* Writable, block-aligned filesystem image. Resetting reloads the original bytes. */
.section .data.ramdisk,"aw",@progbits
.balign 4096
.global ramdisk_begin, ramdisk_end
ramdisk_begin:
.incbin RAM_IMAGE
ramdisk_end:
