"""Summarize one SC serial run. Return 1 on failures, 2 on incomplete logs."""
import sys

ITEMS = "LCD RGB POWER RTC LIGHT IMU MAG NFC HEAD TOUCH YAW PITCH MIC SOUND CAM SD IR_TX IR_RX WIFI BLE".replace("_","-").split()

def analyze(lines):
    result = {}
    done = False
    for line in lines:
        if "SC BEGIN STACKCHAN" in line:
            result.clear()
            done = False
        if "SC END AUTO" in line:
            done = True
        if "SC|" not in line:
            continue
        fields = line.split("SC|",1)[1].strip().split("|",2)
        if len(fields) != 3:
            continue
        key, state, note = fields
        key = key.replace(" ","-")
        if key in ITEMS and state in ("OK","FAIL","CHECK","SKIP"):
            result[key] = (state, note)
    return result, done

if __name__ == "__main__":
    results, done = analyze(sys.stdin)
    for key in ITEMS:
        status, detail = results.get(key, ("MISSING",""))
        print(f"{key:8} {status:8} {detail}")
    if not done or len(results) != len(ITEMS):
        sys.exit(2)
    sys.exit(int(any(s=="FAIL" for s,_ in results.values())))
