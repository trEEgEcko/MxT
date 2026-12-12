clang -O1 -Wall -o generated/mxt_run src/run_main.c src/x86.c src/hle.c src/pe_loader.c src/com.c -lm || exit 1
./generated/mxt_run $EXE 3000000000 -v -f 450 $K -e 50 > generated/chk.txt 2>&1
diff <(grep hash generated/chk.txt) tests/golden_manxtt_v1.txt && echo PASS
