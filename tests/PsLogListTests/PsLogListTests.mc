; // Message table for PsLogListTests, built by mc.exe into the test exe. A
; // throwaway HKCU key names the exe as the EventMessageFile and the
; // ParameterMessageFile of a test source. %0 ends a message without a newline.

MessageIdTypedef=DWORD
LanguageNames=(English=0x409:MSG00409)

MessageId=100
Language=English
Five %1 %2 %3 %4 %5%0
.

MessageId=101
Language=English
Param %1%0
.

MessageId=102
Language=English
Ninety-nine %99 end%0
.
