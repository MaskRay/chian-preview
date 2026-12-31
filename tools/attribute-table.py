#!/usr/bin/env python3
"""Write lib/HIR/AttributeTable.inc, what clang's Attr.td says about the attributes that x86-64 Linux has.

A row: name, spellings, least and most arguments (255: any), what it can stand on, whether another place is an
error, that in words, its number among those that exclude others, and the set of numbers that it excludes.

usage: attribute-table.py SOURCE BUILD, the source of LLVM and a build of it with clang-tblgen
"""
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SOURCE, BUILD = sys.argv[1:]
TD = SOURCE + "/clang/include/clang/Basic/Attr.td"

SPELLINGS = {"GNU": "G", "Std": "S", "gnu": "N", "clang": "C"}
# From the names of Attr.td to AttributePlaces in HIR/Attributes.h.
SUBJECTS = {
    "Function": "Fn|Method", "CXXMethod": "Method", "NonStaticNonConstCXXMethod": "Method", "InlineFunction": "Fn|Method",
    "FunctionLike": "Fn|Method|FnPtr", "HasFunctionProto": "Fn|Method|FnPtr", "Var": "Local|Global|Param",
    "NonParmVar": "Local|Global", "LocalVar": "Local", "NonLocalVar": "Global|Param", "SharedVar": "Global",
    "GlobalVar": "Global", "NonTLSGlobalVar": "Global", "ExternalGlobalVar": "Global", "TLSVar": "Global",
    "ParmVar": "Param", "Field": "Field|BitField", "NonBitField": "Field", "BitField": "BitField", "Record": "Class",
    "CXXRecord": "Class", "Struct": "Class", "Enum": "Enum", "Tag": "Class|Enum", "TypedefName": "Typedef",
    "Namespace": "Namespace", "EnumConstant": "Enumerator", "Label": "Label", "Binding": "Binding",
    "ImplicitObjectParameter": "", "ClassTmpl": "Class", "FunctionTmpl": "Fn|Method",
}


def tblgen(option):
    include = [f"-I{SOURCE}/{d}" for d in ("clang/include", "clang/include/clang/Basic", "llvm/include")]
    command = [BUILD + "/bin/clang-tblgen", option, *include, TD]
    return subprocess.run(command, capture_output=True, text=True, check=True).stdout


def main():
    records = json.loads(tblgen("--dump-json"))
    parsed = tblgen("-gen-clang-attr-parsed-attr-impl")
    of_kind = records["!instanceof"]
    exclusions = [[e["def"] for e in records[x]["Exclusions"]] for x in of_kind["MutualExclusions"]]
    rows = {}
    for name in of_kind["Attr"]:
        a = records[name]
        languages = {o["def"] for o in a["LangOpts"]}
        if languages - {"COnly", "CPlusPlus"} or a["Ignored"]:
            continue
        arches = records[a["Target"]["def"]]["Arches"] if "Target" in a else []
        if arches and "x86_64" not in arches:
            continue
        args = [records[x["def"]] for x in a["Args"]]
        args = [x for x in args if not x["Fake"]]
        least = sum(not x["Optional"] for x in args)
        most = 255 if any("Variadic" in c for x in args for c in x["!superclasses"]) else len(args)
        if a["HasCustomParsing"] or a["AcceptsExprPack"]:
            least, most = 0, 255
        impl = re.search(rf"struct ParsedAttrInfo{name} final(.*?)\n}};", parsed, re.S)
        impl = impl[1] if impl else ""
        places = set()
        subjects = records[a["Subjects"]["def"]] if a["Subjects"] else None
        if "IsStmt=*/1" in impl:
            places.add("Stmt")
        if "IsType=*/1" in impl:
            places.add("Type")
        text, is_error = "", False
        if "err_attribute_invalid_on_decl" in impl:
            is_error = True
        elif subjects:
            for s in subjects["Subjects"]:
                if not s["def"].startswith(("ObjC", "HLSL", "Block")):
                    places |= set(SUBJECTS.get(s["def"], "Stmt" if "Stmt" in s["def"] else "All").split("|"))
            m = re.search(r'(err|warn)_attribute_wrong_decl_type_str\)[^"]*"([^"]*)"', impl)
            is_error, text = bool(m) and m[1] == "err", m[2] if m else ""
        elif name in of_kind["StmtAttr"]:
            is_error = True
        else:
            places.add("All")
        if name == "TypeVisibility":
            # SemaDeclAttr.cpp checks it.
            places, is_error, text = {"Class", "Enum", "Namespace", "Typedef"}, True, "types and namespaces"
        if not is_error:
            places = places & {"Stmt", "Type"} | {"All"}
        group = [x for x in exclusions if name in x]
        for s in a["Spellings"]:
            s = records[s["def"]]
            v, own, space = s["Variety"], s["Name"], s.get("Namespace", "")
            if v == "Clang" or v == "ClangGCC":
                found = {(own, "GNU"), (own, "clang")} | ({(own, "gnu")} if v == "ClangGCC" else set())
            elif v == "GCC":
                found = {(own, "GNU"), (own, "gnu")}
            elif v == "GNU":
                found = {(own, "GNU")}
            elif v in ("CXX11", "C23"):
                found = {(own, "Std") if not space else (own, space) if space in SPELLINGS else (f"{space}::{own}", "Std")}
            else:
                continue
            # Another language does not know the spelling, and ignores it.
            only = {"CXX11": "OnlyCXX", "C23": "OnlyC"}.get(v, "")
            if len(languages) == 1:
                only = "OnlyC" if languages == {"COnly"} else "OnlyCXX"
            for spelling, place in found:
                # Only clang::suppress can be without arguments.
                own_least = 1 if spelling == "gsl::suppress" else least
                row = rows.setdefault((spelling, name), [{}, own_least, most, places, is_error, text, name, group])
                row[0].setdefault(SPELLINGS[place], set()).add(only)
    numbers = {n: i for i, n in enumerate(sorted({r[6] for r in rows.values() if r[7]}))}
    assert len(numbers) <= 32
    with open(ROOT + "/lib/HIR/AttributeTable.inc", "w") as f:
        f.write("// Written by tools/attribute-table.py from clang's Attr.td.\n")
        for (spelling, name), (spaces, least, most, places, is_error, text, _, group) in sorted(rows.items()):
            excluded = sum(1 << numbers[n] for n in {n for g in group for n in g} - {name} if n in numbers)
            of_language = {}
            for space, only in spaces.items():
                of_language.setdefault(only.pop() if len(only) == 1 else "", []).append(space)
            for only, spaces in sorted(of_language.items()):
                on = " | ".join("On" + p for p in sorted((places | {only}) - {""})) or "OnNothing"
                if (least, most) == (0, 255) and places == {"All"} and not group:
                    continue
                f.write(f'{{"{spelling}", {" | ".join(sorted(spaces))}, {least}, {most}, {on}, {str(is_error).lower()}, '
                        f'"{text if is_error else ""}", {numbers.get(name, -1) if group else -1}, {excluded:#x}}},\n')


if __name__ == "__main__":
    main()
