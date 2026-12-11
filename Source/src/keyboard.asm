bits 32

section .text
global keyboard_poll

; Return a keyboard byte (0–255) or -1 if no keyboard byte is ready.
keyboard_poll:
    in al, 0x64         ; Read the controller status.
    test al, 0x01       ; Bit 0 means the controller has a byte waiting.
    jz .no_key

    mov ah, al          ; Save the status before reading the byte into AL.
    in al, 0x60
    test ah, 0x20       ; Bit 5 identifies auxiliary data, such as mouse input.
    jnz .no_key

    movzx eax, al       ; Return the raw byte as a 32-bit C int.
    ret

.no_key:
    mov eax, -1
    ret

section .note.GNU-stack noalloc noexec nowrite progbits
