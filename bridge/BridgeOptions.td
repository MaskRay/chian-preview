include "llvm/Option/LibraryOptions.td"

def BridgeOptions : OptionsStruct<"">;

defm : ValueField<"o", "StringRef", "", "Write the output here">, MetaVarName<"<file>">;
defm : EnumField<"emit", "OutputKind", "OutputKind::Object", "obj,ll,bc,lamvil",
  ["OutputKind::Object", "OutputKind::IR", "OutputKind::Bitcode", "OutputKind::Module"],
  "Object file, LLVM IR as text, LLVM bitcode, or lamvil's IR for -O0 and -O1">;
defm : ValueField<"opt-level", "unsigned", "2", "Optimization level 0, 1 or 2">;
def : AliasOf<"O0", "opt-level=0">;
def : AliasOf<"O1", "opt-level=1">;
def : AliasOf<"O2", "opt-level=2">;
defm : BoolField<"function-sections", "false", "Emit each function into its own section">;
defm : BoolField<"data-sections", "false", "Emit each variable into its own section">;

defm : OptionalValueField<"passes", "StringRef", "Run these passes on each function">, MetaVarName<"<pass,...>">;
defm : ValueField<"bisect-limit", "unsigned", "~0u", "Run only the first N pairs of pass and function">;
defm : BoolField<"print-bisect", "false", "Print the number of each pair of pass and function">;
defm : ValueField<"codegen-limit", "unsigned", "~0u", "Leave all but the first N functions to LLVM's code generator">;
defm : BoolField<"select", "true", "At -O2, select instructions without LLVM">;
defm : BoolField<"encode", "true", "At -O2, allocate registers and encode functions without LLVM">;
defm : BoolField<"verify", "false", "Verify each function after each pass, and the module">;

defm : BoolField<"report-stats", "false", "Report what the older paths compiled, and why">;
defm : BoolField<"report-time", "false", "Report the time of each phase">;
defm : ValueField<"report", "StringRef", "", "Append the report to this file instead of stderr">, MetaVarName<"<file>">;
defm : ValueField<"report-name", "StringRef", "", "Name of the input in the report">;
defm : RepeatedField<"mllvm", "StringRef", "Option for LLVM's libraries">, MetaVarName<"<option>">;
defm : BoolField<"help", "false", "Display the options">;
