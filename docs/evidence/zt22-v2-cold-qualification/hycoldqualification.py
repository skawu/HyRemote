#!/usr/bin/env python3
"""Private synthetic test evidence only. Never reboots or grants a production gate."""
import argparse, hashlib, json, os, pathlib, stat, subprocess, tempfile, uuid, sys
PIN="4559698aa497a6c8428a6819e4fbcedaf712c4bb"
TREE="9f0f81de8c6732c8d32b39651be472da4d310b6e"
HASHES={
"src/runtime/src/detail/hymanagedcredentialstore.cpp":"cd462a6d464a2d9acd973c1e182af9b255ec5244f517b520c5f9bf3254044b7e",
"src/runtime/src/detail/hymanagedcredentialstore_p.h":"dc55f09e97a1e4778270776639a8f878f87555937ac416c57fd447791b464c31",
"src/runtime/src/detail/hysecuritydescriptor.cpp":"3adbe50feeb359df894183237dc7a87b04f8853f598469c5f5f6128219f6a4a6",
"src/runtime/src/detail/hysecuritydescriptor_p.h":"e8f5a955ed6b0f863b76b7f0c6ed8b266fcbdcad03a4275abc0791896a0e8a9a",
"src/runtime/tests/hytestsecuritydescriptor.cpp":"efc402e99a6634baa9461cd4e0c51410169ee5ecce5dabcf28d8aa46e994f4b2"}
CASES=("confirmed","unknown-commit","prepared","unknown-stage")
def die(msg): raise RuntimeError(msg)
def sha(p):
    return hashlib.sha256(pathlib.Path(p).read_bytes()).hexdigest()
def call(*args):
    return subprocess.run(args,check=True,text=True,capture_output=True,timeout=30).stdout.strip()
def boot():
    return str(uuid.UUID(pathlib.Path("/proc/sys/kernel/random/boot_id").read_text().strip()))
def mount(p):
    m=json.loads(call("findmnt","-J","-T",str(p),"-o","SOURCE,FSTYPE,OPTIONS,UUID,MAJ:MIN"))["filesystems"]
    if len(m)!=1: die("mount resolution not unique")
    return m[0]
def eligible(m):
    options=set(m["options"].split(","))
    # Explicitly reject unproven default data mode: obtain actual mount evidence.
    return (m["fstype"]=="ext4" and "rw" in options and m.get("uuid")
            and "data=ordered" in options and not options.intersection({"nobarrier","barrier=0"}))
def protected(p):
    p=pathlib.Path(p)
    if os.geteuid()==0 or not p.is_absolute() or p.resolve(strict=True)!=p: die("must be absolute canonical path, no symlink")
    s=p.lstat()
    if not stat.S_ISDIR(s.st_mode) or s.st_uid!=os.geteuid() or stat.S_IMODE(s.st_mode)!=0o700:
        die("fixture root must be owned 0700")
    return p
def source(root):
    return {p:sha(root/p) for p in HASHES}
def check_inputs(root,binary):
    if source(root)!=HASHES: die("source differs from exact V2 input")
    if call(str(binary),"version")!="6.8.3": die("Qt runtime differs")
    libs={}
    for line in call("ldd",str(binary)).splitlines():
        if "not found" in line:die("linked library unavailable")
        if "=>" in line:
            name,path=line.split("=>",1)
            path=path.strip().split()[0]
            if path.startswith("/"):libs[name.strip()]=sha(path)
    if not any(n.startswith("libQt6Core") for n in libs):die("actual QtCore link missing")
    return {"source_pin":PIN,"source_tree":TREE,"source_hashes":HASHES,
            "binary_sha256":sha(binary),"harness_sha256":sha(pathlib.Path(__file__).with_suffix(".cpp")),
            "driver_sha256":sha(__file__),"linked_libraries_sha256":libs,"qt":"6.8.3"}
def record(root,name,obj):
    p=root/name
    data=(json.dumps(obj,sort_keys=True,indent=2)+"\n").encode()
    fd=os.open(p,os.O_WRONLY|os.O_CREAT|os.O_EXCL|os.O_NOFOLLOW,0o600)
    with os.fdopen(fd,"wb") as f:
        f.write(data);f.flush();os.fsync(f.fileno())
    d=os.open(root,os.O_RDONLY|os.O_DIRECTORY|os.O_NOFOLLOW)
    try:os.fsync(d)
    finally:os.close(d)
    return p,hashlib.sha256(data).hexdigest()
def receipt(root):
    path=root/"before.json"
    fd=os.open(path,os.O_RDONLY|os.O_NOFOLLOW)
    with os.fdopen(fd,"rb") as f:
        s=os.fstat(f.fileno())
        if not stat.S_ISREG(s.st_mode) or s.st_uid!=os.geteuid() or stat.S_IMODE(s.st_mode)!=0o600 or s.st_nlink!=1:
            die("receipt protection failed")
        raw=f.read(65537)
        after=os.fstat(f.fileno())
        if len(raw)>65536 or len(raw)!=s.st_size or after.st_size!=s.st_size:
            die("receipt exceeds bound or changed while read")
        return json.loads(raw),hashlib.sha256(raw).hexdigest()
ALLOWED={
"confirmed":{"EXACT_CONFIRMED_REQUALIFIED"},
"unknown-commit":{"EXACT_INTENT_NEW_PROOF_ORIGINAL_UNKNOWN","REFUSED_ORIGINAL_UNKNOWN"},
"prepared":{"PREPARED_OR_UNVERIFIABLE_REFUSED"},
"unknown-stage":{"UNKNOWN_STAGE_RETAINED_REFUSED"}}
def execute_case(root,name,args,timeout=30):
    # Per-case receipt is always bounded/sanitized, including timeout/nonzero.
    # Neither stdout nor stderr arbitrary content is persisted or echoed.
    info={"case":name,"status":"FAIL","returncode":None,"reason":"unstarted"}
    try:
        p=subprocess.run(args,text=True,capture_output=True,timeout=timeout,check=False)
        info["returncode"]=p.returncode
        info["reason"]="nonzero_exit" if p.returncode else "malformed_or_unqualified_result"
        try:
            if len(p.stdout)>4096:raise ValueError("result too long")
            d=json.loads(p.stdout)
            if (d.get("case")==name and d.get("qt")=="6.8.3" and d.get("result") in ALLOWED[name]|{"FAIL"}
                and type(d.get("queryTrace")) is bool and type(d.get("loadTrace")) is bool):
                info.update({"result":d["result"],"queryTrace":d["queryTrace"],"loadTrace":d["loadTrace"]})
                if p.returncode==0 and d["result"] in ALLOWED[name]:
                    info.update(status="PASS",reason="validated_private_result")
        except (ValueError,AttributeError,TypeError):
            pass
    except subprocess.TimeoutExpired:
        info["reason"]="timeout"
    except OSError:
        info["reason"]="execution_error"
    record(root,"case-result-"+name+".json",info)
    return info
def main():
    p=argparse.ArgumentParser()
    p.add_argument("mode",choices=("probe","prepare","verify"))
    p.add_argument("--root",required=True,type=pathlib.Path)
    p.add_argument("--source-root",type=pathlib.Path)
    p.add_argument("--binary",type=pathlib.Path)
    p.add_argument("--before-sha",help="independently preserved before receipt digest required to verify")
    p.add_argument("--dry-run",action="store_true",help="only synthetic process fixture; never eligible for qualification")
    a=p.parse_args()
    root=protected(a.root)
    actual=mount(root)
    if a.mode=="probe":
        print(json.dumps({"boot_id":boot(),"mount":actual,"eligible":bool(eligible(actual)),
                          "result":"READ_ONLY_REQUIRES_INDEPENDENT_RESOURCE_CONTROL"},sort_keys=True));return
    if not a.source_root or not a.binary:die("exact source root and binary required")
    ident=check_inputs(a.source_root,a.binary)
    if a.mode=="prepare":
        if not a.dry_run and not eligible(actual):die("NOT_VERIFIED: ext4 volume qualification missing")
        run=pathlib.Path(tempfile.mkdtemp(prefix="zt22-cold-",dir=root))
        cases=[]
        for case in CASES:
            cases.append(json.loads(call(str(a.binary),"prepare",str(run),case)))
        rec={"schema":"hyremote.zt22.private-cold-evidence/1","run_id":str(uuid.uuid4()),"boot_id":boot(),
             "mount":mount(run),"input":ident,"dry_run":a.dry_run,"cases":cases,
             "qualification":"PROCESS_ONLY" if a.dry_run else "PENDING_CONTROLLED_RESTART",
             "physical_power_cut":"NOT_VERIFIED"}
        path,digest=record(run,"before.json",rec)
        print(json.dumps({"run":str(run),"receipt":str(path),"receipt_sha256":digest,
                          "result":rec["qualification"],"reboot_invoked":False},sort_keys=True));return
    if a.dry_run:die("verify has no dry-run override")
    old,before_digest=receipt(root)
    if not a.before_sha or a.before_sha!=before_digest:die("independently recorded receipt SHA missing or mismatched")
    if old.get("schema")!="hyremote.zt22.private-cold-evidence/1":die("wrong receipt schema")
    if old.get("boot_id")==boot():die("NOT_VERIFIED: same live OS boot; no private query/load executed")
    if old.get("dry_run") or old.get("qualification")!="PENDING_CONTROLLED_RESTART":die("NOT_VERIFIED: process-only receipt")
    if old.get("input")!=ident:die("source, binary or harness mismatch")
    if not eligible(actual) or not eligible(old["mount"]) or old["mount"]["uuid"]!=actual["uuid"]:die("persistent ext4 UUID/mount mismatch")
    if tuple(c["case"] for c in old["cases"])!=CASES:die("unrecognized or incomplete case set")
    record(root,"after-attempt.json",{"before_sha256":a.before_sha,"boot_id":boot(),"result":"ATTEMPT_STARTED_ONCE"})
    out=[]
    for c in old["cases"]:
        out.append(execute_case(root,c["case"],[str(a.binary),"verify",str(root),c["case"],c["epoch"],c["token"],c["expectedRevision"],old["boot_id"]]))
    if any(c["status"]!="PASS" for c in out):die("one or more private cases failed; individual receipts retained, no qualifying after")
    path,digest=record(root,"after.json",{"before_sha256":before_digest,"boot_id":boot(),"mount":actual,
                        "input":ident,"cases":out,"qualification":"CONTROLLED_RESTART_PRIVATE_EVIDENCE_ONLY",
                        "physical_power_cut":"NOT_VERIFIED","production_gate":"DISABLED",
                        "independent_resource_control_record":"REQUIRED"})
    print(json.dumps({"receipt":str(path),"receipt_sha256":digest,"result":"PRIVATE_EVIDENCE_REVIEW_REQUIRED"},sort_keys=True))
if __name__=="__main__":
    try:main()
    except (RuntimeError,OSError,ValueError,KeyError,subprocess.SubprocessError) as e:
        print("REFUSED: "+str(e),file=sys.stderr);sys.exit(2)
