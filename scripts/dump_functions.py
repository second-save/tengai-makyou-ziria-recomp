# Ghidra headless script: dump first N functions from analyzed binary
#@category 
#@author 

from ghidra.program.model.listing import FunctionIterator
from ghidra.app.cmd.function import GetFunctionAtAction

numFunctions = 50

def dump_functions(program):
    listing = program.getListing()
    functions = listing.getFunctions(True)  # True = forward scan from entry
    
    results = []
    count = 0
    for fn in functions:
        if count >= numFunctions:
            break
        name = fn.getName()
        start = fn.getEntryPoint()
        end = fn.getBody().getMaxAddress()
        sig = str(fn.getSignature())
        results.append(f"FUNC {count+1}: {name} @ {start.toString()}  end={end.toString()}  sig={sig}")
        count += 1
    
    print("=" * 80)
    print(f"DUMPED {count} FUNCTIONS from {listing.getNumberOfFunctions()} total")
    print("=" * 80)
    for line in results:
        print(line)
    
    return "\n".join(results)

if __name__ == "__main__":
    try:
        result = dump_functions(currentProgram)
        print("\n\n###RAW###\n" + result)
    except Exception as e:
        print(f"ERROR: {e}")
        import traceback
        traceback.print_exc()
