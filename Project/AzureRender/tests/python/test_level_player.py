import engine_paths  # Shared tool imports for direct runs and discovery.
import json,pathlib,subprocess,sys,tempfile,time
from level_sampling_probe import check_level_sampling


def main():
    exe=pathlib.Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as directory:
     root=pathlib.Path(directory);project=root/'game'
     subprocess.run([str(exe),'--create-project',str(project)],check=True,capture_output=True)
     config=json.loads((project/'project.azureproject').read_text());config['startupScene']='assets:/start.azurelevel';(project/'project.azureproject').write_text(json.dumps(config))
     level={'schemaVersion':1,'id':'json-level','sceneType':'character','resources':[{'id':'mesh','asset':'engine:/assets_public/test_model.gltf'}], 'nodes':[{'id':'hero','resourceId':'mesh','components':{'azure.transform':{'type':'azure.transform','version':1,'data':{'translation':[0,0,0]}}}}]}
     (project/'assets/start.azurelevel').write_text(json.dumps(level));report=root/'runtime.json'
     result=subprocess.run([str(exe),'--project',str(project/'project.azureproject'),'--smoke-frames','4','--fixed-frame-step','--runtime-report',str(report)],cwd=root,capture_output=True,text=True)
     assert result.returncode==0,result.stdout+result.stderr
     assert 'VUID-' not in result.stderr and 'Validation Error' not in result.stderr
     assert 'Allocator after unload: buffers=0 images=0' in result.stdout
     data=json.loads(report.read_text());assert data['scene']=='json-level' and data['nodes'][0]['id']=='hero'
     (root/'captures/gpu_capabilities.json').unlink(missing_ok=True)
     report=root/'reload.json';log=root/'reload.log'
     with log.open('w') as output:
      # This fixed-step microbatch checks hot reload, not real-time frame pacing.
      process=subprocess.Popen([str(exe),'--project',str(project/'project.azureproject'),'--smoke-frames','3000','--fixed-frame-step','--set','runtime.maxFrameRate=0','--set','developer.levelAutoRefresh=true','--runtime-report',str(report)],cwd=root,stdout=output,stderr=subprocess.STDOUT)
      try:
       deadline=time.monotonic()+20
       while not (root/'captures/gpu_capabilities.json').exists():
        assert process.poll() is None,log.read_text()
        assert time.monotonic()<deadline,'Player initialization timed out'
        time.sleep(0.05)
       def replace_level(payload):
        replacement=root/'replacement.tmp'
        replacement.write_text(payload)
        replacement.replace(project/'assets/start.azurelevel')

       # Keep invalid input in place until the running session actually rejects it.
       replace_level('{broken')
       rejection='Cannot parse asset assets:/start.azurelevel'
       while rejection not in log.read_text(errors='replace'):
        assert process.poll() is None,log.read_text(errors='replace')
        assert time.monotonic()<deadline,log.read_text(errors='replace')
        time.sleep(0.05)
       assert 'Level committed:' not in log.read_text(errors='replace')
       level['nodes'][0]['components']['azure.transform']['data']['translation']=[1,0,0]
       replace_level(json.dumps(level))
       assert process.wait(timeout=45)==0,log.read_text()
      finally:
       if process.poll() is None:
        process.terminate()
        try:process.wait(timeout=5)
        except subprocess.TimeoutExpired:process.kill();process.wait()
     data=json.loads(report.read_text());assert data['levelRevision']>=2 and data['nodes'][0]['translation'][0]==1,data
     text=log.read_text()
     assert text.count('Level committed: json-level')==1 and text.index(rejection)<text.index('Level committed: json-level')
     assert data['levelRevision']==2
     assert 'VUID-' not in text and 'Validation Error' not in text and 'Allocator after unload: buffers=0 images=0' in text
     print('Native JSON level, reflected components, failed reload retention and Vulkan hot reload passed')
     for samples in (2,4,3):
      check_level_sampling(exe, root/f"route-{samples}", samples)


if __name__ == "__main__":
    main()
