/* SPDX-License-Identifier: GPL-2.0-or-later
 * Dark Souls III (CUSA07439 01.03) import suffixes -> the suffixes this runtime's tables use (Bloodborne's eboot).
 * A suffix is "#<library letter>#<module letter>" in the main eboot's numbering; bb-prepare writes every import,
 * libc.prx's and libSceFios2.prx's included, in that numbering. Derived by matching DS3's imports with the scoped
 * NIDs the runtime already names (tools/ds3/import_coverage.py). Same letters in both games are left out.
 * Not in Bloodborne: libSceCoredump #v#J, libSceJson2 #Y#Z, libSceNpTus #U#V, libSceZlib #q#r (kept as they are). */
{"#u#u", "#q#q"}, /* libc */
{"#t#J", "#p#J"}, /* libkernel */
{"#e#f", "#c#d"}, /* libSceAppContent */
{"#a#b", "#Y#Z"}, /* libSceAudioIn */
{"#o#p", "#m#n"}, /* libSceAvPlayer */
{"#b#c", "#Z#a"}, /* libSceCommonDialog */
{"#d#e", "#b#c"}, /* libSceImeDialog */
{"#V#W", "#U#V"}, /* libSceMouse */
{"#l#m", "#j#k"}, /* libSceMsgDialog */
{"#Z#a", "#X#Y"}, /* libSceNpAuth */
{"#m#n", "#k#l"}, /* libSceNpCommerce */
{"#j#k", "#h#i"}, /* libSceNpProfileDialog */
{"#s#t", "#o#p"}, /* libSceNpScore */
{"#n#o", "#l#m"}, /* libSceNpTrophy */
{"#X#Y", "#W#X"}, /* libSceNpWebApi */
{"#p#q", "#n#o"}, /* libScePlayGo */
{"#f#g", "#d#e"}, /* libSceSaveDataDialog */
{"#W#X", "#V#W"}, /* libSceSystemService */
{"#k#l", "#i#j"}, /* libSceVoice */
