"""Build the unsigned shortcut on the Mac so the key never leaves it. usage: make_shortcut.py HOST"""
import plistlib,sys,uuid
from pathlib import Path as P
H=P(__file__).resolve().parent;key=(H/'phone.key').read_text().strip();host=sys.argv[1]
u=[str(uuid.uuid4()).upper() for _ in range(3)]
att=lambda i,n:{'Value':{'Type':'ActionOutput','OutputUUID':u[i],'OutputName':n},'WFSerializationType':'WFTextTokenAttachment'}
txt=lambda s:{'Value':{'string':s},'WFSerializationType':'WFTextTokenString'}
A=lambda i,**p:{'WFWorkflowActionIdentifier':'is.workflow.actions.'+i,'WFWorkflowActionParameters':p}
inp={'Value':{'Type':'ExtensionInput'},'WFSerializationType':'WFTextTokenAttachment'}
acts=[A('image.resize',UUID=u[0],WFImage=inp,WFImageResizeWidth='1200'),
 A('image.convert',UUID=u[1],WFInput=att(0,'Resized Image'),WFImageFormat='JPEG',WFImagePreserveMetadata=False),
 A('downloadurl',UUID=u[2],WFURL=f'http://{host}:47160/photo',WFHTTPMethod='POST',ShowHeaders=True,WFHTTPBodyType='File',WFRequestVariable=att(1,'Converted Image'),
   WFHTTPHeaders={'Value':{'WFDictionaryFieldValueItems':[{'WFItemType':0,'WFKey':txt('X-Charm-Key'),'WFValue':txt(key)}]},'WFSerializationType':'WFDictionaryFieldValue'}),
 A('notification',WFNotificationActionTitle='Agent Charm',WFNotificationActionBody={'Value':{'string':'\ufffc','attachmentsByRange':{'{0, 1}':att(2,'Contents of URL')['Value']}},'WFSerializationType':'WFTextTokenString'})]
d=dict(WFWorkflowMinimumClientVersion=900,WFWorkflowMinimumClientVersionString='900',WFWorkflowClientVersion='2302.0.4',WFWorkflowIcon=dict(WFWorkflowIconStartColor=4251333119,WFWorkflowIconGlyphNumber=59511),
 WFWorkflowTypes=['ActionExtension'],WFWorkflowInputContentItemClasses=['WFImageContentItem'],WFWorkflowOutputContentItemClasses=[],WFWorkflowImportQuestions=[],WFWorkflowHasShortcutInputVariables=True,
 WFWorkflowNoInputBehavior=dict(Name='WFWorkflowNoInputBehaviorAskForInput',Parameters=dict(ItemClass='WFPhotoMediaItem')),WFWorkflowActions=acts)
(H/'unsigned.shortcut').write_bytes(plistlib.dumps(d,fmt=plistlib.FMT_BINARY));print('built for',host)
