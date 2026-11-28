"""Host unit test for lockstep netplay packet encoding and ring buffer."""
import build,build_probe

def main():
    out=build.BUILD/'netplay-host';out.mkdir(exist_ok=True)
    binary=out/'check'
    args=['g++','-std=c++20','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-omit-frame-pointer',
          '-I'+str(build.TARGET/'include'),str(build.TARGET/'tests/netplay.cpp'),'-o',str(binary)]
    build_probe.run(args)
    p=build_probe.run([binary])
    print(p.stdout.strip())

if __name__=='__main__':main()
