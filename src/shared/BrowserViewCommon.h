/* Copyright 2026 the SumatraPDF project authors (see AUTHORS file).
   License: GPLv3 */
TempStr ChmMimeFromPathTemp(Str path, Str data);
TempStr JsEscapeTemp(Str s);
extern const char* kFindInPageJs;

// Additional HTTP response policy for local browser-backed documents.
Str LocalDocumentContentPolicy(bool readerScripts);
bool IsExternalDocumentLink(Str url);
extern const char* kTrustedDocumentLinkJs;
