import { ApiError, request } from '@/services/api';
import { getSupabase } from '@/services/supabase';

export type DoorAction = 'lock' | 'unlock';

export type HouseDoor = {
  id: string;
  name: string;
};

export async function getHouseDoors(houseId: string): Promise<HouseDoor[]> {
  //using the signed-in client so door discovery follows the existing database permissions.
  const client = await getSupabase();
  const { data, error } = await client.from('devices')
    .select('id,name,device_key')
    .eq('unit_id', houseId)
    .in('status', ['active', 'offline'])
    .order('name')
    .order('id');
  if (error) throw new ApiError('request-failed', 'Could not load this house’s doors.');
  return (data ?? []).map(door => ({
    id: door.id,
    name: door.name?.trim() || door.device_key,
  }));
}

export async function sendDoorCommand(houseId: string, doorId: string, action: DoorAction): Promise<void> {
  await request(
    `/api/v1/houses/${encodeURIComponent(houseId)}/doors/${encodeURIComponent(doorId)}/commands`,
    { method: 'POST', body: { action } },
  );
}
