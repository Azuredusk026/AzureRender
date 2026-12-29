"""Source-driven prop records and disjoint visibility states."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_prop_variants import kind_schema, read_kinds, expand


SCRIPT = """
enum FruitKind {None=0, Pear=7, Apple=11}
enum FruitRarity {Normal=3,Rare=9}
void Setup(){
 foreach(FruitKind key in FastEnum.GetValues<FruitKind>()){
    FruitKindRecord item=_list.GetFruitKindRecord(key);
    if(item!=null){switch(item.Rarity){
      case FruitRarity.Normal: regular.Add(key);break;
      case FruitRarity.Rare: specials.Add(key);break;
    }}
 }}
void ChangeKind(){
 float threshold=master.LeaveChairData.ColorChance;
 float n=Random.Range(0f,100f);
 List<FruitKind> pool=((specials.Count!=0&&n<=threshold)?specials:regular);
 if(pool.Count==0){pool=((regular.Count!=0&&n<=threshold)?regular:specials);}
 if(pool.Count==0){return;}
 ApplyKind(Lotteriea.Select((IReadOnlyList<FruitKind>)pool));
}
void ApplyKind(FruitKind key){
 FruitKindRecord item=_list.GetFruitKindRecord(key);
 front.sharedMesh=item.Slice;
 display.sharedMaterial=item.Color;
}
"""


def record(i, rare):
    return dict(Key=str(i),Value=dict(Rarity=str(rare), Slice={"guid":"mesh"+str(i),"fileID":"5"},
                                     Color={"guid":"light","fileID":"7"}))


class PropVariantTests(unittest.TestCase):
    def test_inspect_table_and_rarity_from_method(self):
        schema=kind_schema(SCRIPT)
        self.assertEqual(schema["bindings"],[("front","display","Slice","Color")])
        self.assertEqual((schema["master"],schema["chance"],schema["category"]),("_list","ColorChance","Fruit"))
        rows=read_kinds(schema,[record(11,9),record(7,3)])
        self.assertEqual([(q["name"],q["rare"]) for q in rows],[("Pear",False),("Apple",True)])
        self.assertEqual([q["rare"] for q in read_kinds(schema,[record(11,3),record(7,3)])],[False,False])

    def test_ambiguous_source_records_and_missing_surfaces_are_rejected(self):
        schema=kind_schema(SCRIPT)
        damaged=record(7,3)
        damaged["Value"]["Slice"]["fileID"]="0"
        for rows in ([record(7,3)], [damaged,record(11,9)], [record(7,3),record(7,3)],
                     [record(7,1),record(11,3)],[record(1,3),record(7,3),record(11,9)]):
            with self.assertRaises(ValueError):
                read_kinds(schema,rows)
        for old,new in (("item.Color","other.Color"),("n<=threshold","n>threshold"),
                        ("specials.Add(key)","regular.Add(key)"),("FruitKind key in","OtherKind key in")):
            with self.subTest(value=new),self.assertRaises(ValueError):
                kind_schema(SCRIPT.replace(old,new))

    def test_variant_choice_keeps_one_identity_per_pose(self):
        cells=[[],[20],[21],[20,21]]
        self.assertEqual(expand(cells,[{20:301,21:302},{20:401,21:402}]),
                         [[],[301],[302],[301,302],[401],[402],[401,402]])
        for replacements in ([],[{20:1}], [{20:1,21:1}],[{20:1,21:2}]*12):
            with self.assertRaises(ValueError):
                expand(cells,replacements)

    def test_no_fallback_requires_nonempty_pools(self):
        selection="""List<FruitKind> pool=((!(Random.Range(0f,100f)<=threshold))?regular:specials);
                     int index=Random.Range(0,pool.Count); ApplyKind(pool[index]);"""
        source=SCRIPT[:SCRIPT.index("float n=")]+selection+SCRIPT[SCRIPT.index("}\nvoid ApplyKind"):]
        schema=kind_schema(source)
        self.assertFalse(schema["fallback"])
        self.assertEqual(len(read_kinds(schema,[record(7,3),record(11,9)])),2)
        with self.assertRaises(ValueError):
            read_kinds(schema,[record(7,3),record(11,3)])

    def test_missing_second_piece_only_uses_declared_fallback(self):
        source=SCRIPT.replace("display.sharedMaterial=item.Color;", """
            display.sharedMaterial=item.Color;
            ApplyMesh(back,other,(item.Back!=null)?item.Back:item.Slice,
                                 (item.Tint!=null)?item.Tint:item.Color);
        """)+"""
        void ApplyMesh(MeshFilter f, Renderer r, Mesh m, Material t){
            if(f!=null){f.sharedMesh=m;}
            if(r!=null&&t!=null){r.sharedMaterial=t;}
        }
        """
        schema=kind_schema(source)
        rows=read_kinds(schema,[record(7,3),record(11,9)])
        self.assertEqual(rows[1]["refs"]["Back"]["guid"],"mesh11")
        self.assertEqual(rows[1]["refs"]["Tint"]["guid"],"light")
        for old,new in (("item.Tint:item.Color","item.Tint:item.Unknown"),
                        ("item.Tint:item.Color","item.Tint:item.Slice"),
                        ("f.sharedMesh=m","f.sharedMesh=other")):
            with self.subTest(value=new),self.assertRaises(ValueError):
                kind_schema(source.replace(old,new))
