miniz 3.0.2 (https://github.com/richgel999/miniz, tag 3.0.2, commit 293d4db1b7d0ffee9756d035b9ac6f7431ef8492), MIT
licence (LICENSE). The .c and .h files are its own, unchanged, but for miniz_export.h, which its CMake writes and is
ours here (MINIZ_EXPORT empty: linked statically). The runtime reads texture pack zips with it (app/pack_import.cpp,
F1 > Textures > Import texture pack).
