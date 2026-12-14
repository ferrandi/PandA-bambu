#!/bin/bash
script_dir="$(dirname $(readlink -e $0))"
BATCH_ARGS=("--simulate --generate-interface=INFER")
BATCH_ARGS_OPAQUE=("--simulate --generate-interface=INFER" --bambu-parameter=opaque-pointers=1)
OUT_SUFFIX="bambu_specific_test7"

python3 $script_dir/../../etc/scripts/mantis.py --tool=bambu  \
   --args="--configuration-name=CLANG16 --compiler=I386_CLANG16 ${BATCH_ARGS[*]}" \
   --args="--configuration-name=CLANG16_OPAQUE --compiler=I386_CLANG16 ${BATCH_ARGS_OPAQUE[*]}" \
   --args="--configuration-name=CLANG19 --compiler=I386_CLANG19 ${BATCH_ARGS[*]}" \
   -lbambu_specific_test7_list \
   -o "out_${OUT_SUFFIX}" -b "$script_dir/bambu_specific_test7" \
   "$@"

status=$?
if [[ $status -ne 0 ]]; then
   exit $status
fi

# CSROA has to refuse these: bambu must stop with its diagnostic instead of producing a design.
# TMPDIR keeps the reproducer clang writes on a fatal error inside the output directory.
for src in "$script_dir"/bambu_specific_test7/reject/*.cpp; do
   name="$(basename "$src" .cpp)"
   for opaque in 0 1; do
      dir="out_${OUT_SUFFIX}/reject/${name}_opaque${opaque}"
      rm -rf "$dir"
      mkdir -p "$dir"
      if (cd "$dir" && TMPDIR="$PWD" bambu "$src" --top-fname=top --compiler=I386_CLANG16 \
         --generate-interface=INFER --bambu-parameter=opaque-pointers=${opaque} > bambu.log 2>&1); then
         echo "CSROA accepted ${name} (opaque-pointers=${opaque}), see ${dir}/bambu.log" >&2
         exit 1
      fi
      if ! grep -Fq "Unsupported use of an array-partitioned object" "${dir}/bambu.log"; then
         echo "${name} (opaque-pointers=${opaque}) failed without the CSROA diagnostic, see ${dir}/bambu.log" >&2
         exit 1
      fi
   done
done

for conf in CLANG16 CLANG16_OPAQUE CLANG19; do
   log="out_${OUT_SUFFIX}/${conf}/template_inline_pragma/execution.log"
   if [[ -f "$log" ]] && grep -Fq "HLS pragma not associated to any decl" "$log"; then
      echo "Unexpected HLS pragma association warning in ${log}" >&2
      exit 1
   fi
done

exit 0
