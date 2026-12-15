# COMPAT-5: keyboard, events and residual compatibility

User confirmed all CTests on c7b8835. Close COMPAT-4 for practical
compatibility; no new claim of exact stock graphics equivalence.

## Cooked input and keyboard events

Direct stock ROM inspection (B000 base): E3D6..E3ED tests console
flag 12 and invokes E2B7, the same cooked decoder used by 29h.
E2B7..E2F9 handles pending converted bytes and ordinary ANK to
Shift-JIS conversion. Compatible asynchronous events previously
called cooked_dequeue, whose wire conversion depended on end_cmd
being 29h. Add an explicit wire consumer entry, preserving the
ordinary editor/graphics cursor path. Use one byte at 92F0 (private
RAM), not shared drawing scratch. Test 81/C0 and F9/DF event pairs,
raw auxiliary mode, and ordering across ACK with following ASCII.

29h explicit flush previously discarded FIFO and PF expansion but
not a pending converted trail. Clear it as a practical flush fix;
stock E34D clears raw count/pointers and PF state, so exact stock
pending-trail behavior is not claimed. Test pending trail plus raw
input and verify empty poll/count. No hardware or timing changes.
Local assembler and CTest not run; ROM space needs verification.

Remaining: review keyboard allocation and raw/cooked/PF interactions,
event arbitration and completion/continuation handshake, and residual
observed ABI issues. Retain the established FIFO capacities and avoid
exact undocumented timing or light-pen work absent guest need.
