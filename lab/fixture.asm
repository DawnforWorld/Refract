; A fixed, linked x64 arithmetic program. Only the lab's own child calls it.
option casemap:none

.data
public LabCell
LabCell DWORD 0

.code
public LabEntry, LabEnd
LabStart proc
    xor eax, eax
    int 3
LabEntry label byte
    mov eax, 10
    add eax, 20
    mov dword ptr [rcx], eax
    sub eax, 7
    mov eax, dword ptr [rcx]
    xor eax, 1
LabEnd label byte
    ret
LabStart endp
end
