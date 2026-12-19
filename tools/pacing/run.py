#!/usr/bin/env python3
"""macOS arm64, JDK 25. Supply your own unmodified 26.4.1 client jar. No game launch."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

here = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('client', type=Path)
parser.add_argument('output', type=Path)
parser.add_argument('--interactive', action='store_true', help='Request user-interactive QoS on this test thread only')
args = parser.parse_args()
if not args.client.is_file():
    parser.error('Client jar not found')
jdk = Path(os.environ['JAVA_HOME']) / 'bin'
args.output.mkdir(parents=True)
with tempfile.TemporaryDirectory(prefix='wait-test-') as work:
    lib = Path(work) / 'deadline.dylib'
    subprocess.run(['clang','-Wall','-Werror','-O2','-fPIC','-dynamiclib',here/'Deadline.c','-o',lib],check=True)
    subprocess.run([jdk/'javac','-cp',args.client,'-d',work,here/'WaitBench.java'],check=True)
    cmd = [jdk/'java','--enable-native-access=ALL-UNNAMED','-cp',work+os.pathsep+str(args.client),'WaitBench',lib]
    if args.interactive:
        cmd.append('--interactive')
    with (args.output/'intervals.csv').open('x') as out, (args.output/'thread.txt').open('x') as err:
        subprocess.run(cmd, stdout=out, stderr=err, check=True)
subprocess.run([sys.executable,here/'report.py',args.output],check=True)
